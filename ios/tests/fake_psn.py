#!/usr/bin/env python3
"""A PSN with one PS5 in it, for psn_test. Everything stays on this machine, but for asking STUN servers.

fake_psn.py <folder with leaf.pem and leaf.key> <command...>
{http} and {notices} in the command become the ports. Its result is ours; then what the PS5 was told is checked, too.
"""
import base64, hashlib, http.server, json, queue, secrets, socket, ssl, subprocess, sys, threading, urllib.parse

ACCOUNT = int.from_bytes(bytes([1, 2, 3, 4, 5, 6, 7, 0xF8]), "little")
DUID, ROOM, NAME = "00000007aAbB" + "0" * 52, "room-1", bytes(range(100, 120))
notices, wrong, seen = queue.Queue(), [], []


def expect(good, what):
    if not good:
        wrong.append(what)


def signed(n):
    return n - (1 << 64) if n >> 63 else n


class Path(threading.Thread):
    """The PS5's end of a path: answers knocks and knocks back."""
    def __init__(self, sid):
        super().__init__(daemon=True)
        self.sid, self.peer = sid, None
        self.s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.s.bind(("127.0.0.1", 0))
        self.places = [{"type": "LOCAL", "addr": "127.0.0.1", "mappedAddr": "0.0.0.0", "port": self.s.getsockname()[1], "mappedPort": 0},
                       {"type": "LOCAL", "addr": "fe80::1", "mappedAddr": "0.0.0.0", "port": 9303, "mappedPort": 0}]
        self.start()

    def run(self):
        while True:
            p, who = self.s.recvfrom(1500)
            if not self.peer or len(p) != 88:
                continue
            name, sid = self.peer
            expect(p[4:24] == name and p[36:56] == NAME, "names in a knock")
            expect(p[68:72] == sid.to_bytes(2, "big") + self.sid.to_bytes(2, "big"), "numbers in a knock")
            if p[0] == 6:
                head = NAME.ljust(32, b"\0") + name.ljust(32, b"\0") + self.sid.to_bytes(2, "big") + sid.to_bytes(2, "big") + b"\0\0\0"
                self.s.sendto(b"\7\0\0\0" + head + p[75:80] + bytes(8), who)
                self.s.sendto(b"\6\0\0\0" + head + bytes(13), who)


class Console:
    def __init__(self):
        self.paths, self.sent = [], 10

    def tell(self, action, number, request):
        # As the PS5 does it: without a value for localPeerAddr.
        request = json.dumps(request, separators=(",", ":")).replace('"localPeerAddr":null', '"localPeerAddr":')
        body = f'{{"action":"{action}","reqId":{number},"error":0,"connRequest":{request}}}'
        push("rps:sessionMessage:created", {"sessionMessage": {"payload": "ver=1.0, type=text, body=" + body}})

    def offer(self, again=False):
        if not again:
            self.paths.append(Path(500 + len(self.paths)))
        path = self.paths[-1]
        self.sent += 1
        self.tell("OFFER", self.sent, {"sid": path.sid, "peerSid": 0, "skey": "", "natType": 2, "candidate": path.places,
                                       "defaultRouteMacAddr": "", "localPeerAddr": None, "localHashedId": base64.b64encode(NAME).decode()})

    def heard(self, m):
        action, number, r = m["action"], m["reqId"], m["connRequest"]
        seen.append(action)
        if action == "OFFER":
            path = self.paths[-1]
            expect(list(r) == ["sid", "peerSid", "skey", "natType", "candidate", "defaultRouteMacAddr", "localPeerAddr", "localHashedId"],
                   "the order in an offer")
            expect(r["peerSid"] == path.sid and r["natType"] == 2 and r["candidate"][-1]["type"] == "LOCAL", "an offer")
            path.peer = base64.b64decode(r["localHashedId"]), r["sid"]
            self.tell("RESULT", number, {})
        elif action == "ACCEPT":
            c = r["candidate"][0]
            expect(c["addr"] == "127.0.0.1" and c["port"] == self.paths[-1].places[0]["port"] and c["mappedPort"] > 0 and
                   c["mappedAddr"] != "0.0.0.0" and r["natType"] == 0, "an accept")
            self.tell("RESULT", number, {})
            self.offer(again=True)  # the console repeats itself
            self.sent += 1
            self.tell("ACCEPT", self.sent, {})
            if len(self.paths) == 1:
                self.offer()


console = Console()


def push(kind, data):
    notices.put({"dataType": "psn:sessionManager:sys:" + kind, "body": {"data": data}})


class Web(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *_):
        pass

    def reply(self, value, status=200):
        data = b"" if value is None else json.dumps(value).encode()
        self.send_response(status)
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def any(self):
        raw = self.rfile.read(int(self.headers.get("Content-Length") or 0)).decode()
        path = urllib.parse.urlsplit(self.path)
        if path.path == "/oauth/token":
            form = dict(urllib.parse.parse_qsl(raw))
            expect(self.headers["Authorization"].startswith("Basic ") and "sessionManager:remotePlaySession" in form["scope"], "asking for a key")
            if form.get("refresh_token") == "old":
                return self.reply({}, 400)
            n = 1 if form["grant_type"] == "authorization_code" else 2
            return self.reply({"access_token": f"token-{n}", "refresh_token": f"refresh-{n}"})
        if path.path == "/oauth/token/token-1":
            return self.reply({"user_id": str(ACCOUNT)})
        expect(self.headers["Authorization"] == "Bearer token-2" and self.headers["User-Agent"] == "RpNetHttpUtilImpl", "headers")
        if path.path == "/push":
            return self.reply({"fqdn": "localhost:" + urllib.parse.parse_qs(path.query)["port"][0]})
        if path.path.endswith("/me/clients"):
            return self.reply({"clients": [
                {"duid": "1", "device": {"name": "PS5-Off", "enabledFeatures": ["other"]}},
                {"duid": DUID, "device": {"name": "PS5-Test", "enabledFeatures": ["other", "remotePlay"]}}]})
        if self.command == "DELETE":
            seen.append("DELETE")
            expect(self.headers["X-PSN-SESSION-MANAGER-SESSION-IDS"] == ROOM, "leaving the room")
            return self.reply(None, 204)
        expect("\\/" not in raw, "escaped slashes")
        body = json.loads(raw)
        if path.path.endswith("/remotePlaySessions"):
            me = body["remotePlaySessions"][0]["members"][0]
            expect(list(me) == ["accountId", "deviceUniqueId", "platform", "pushContexts"], "making a room")
            return self.reply({"remotePlaySessions": [{"sessionId": ROOM, "members": [{"accountId": str(ACCOUNT)}]}]})
        if path.path.endswith("/me/commands"):
            detail = body["commandDetail"]
            first = json.loads(detail["parameters"]["initialParams"])
            expect(list(first) == ["accountId", "roomId", "sessionId", "clientType", "data1", "data2"] and
                   first["accountId"] == signed(ACCOUNT) and len(base64.b64decode(first["data1"])) == 16, "the call")
            if detail["duid"] == DUID:
                push("rps:members:created", {"members": [{"deviceUniqueId": DUID.upper()}]})
                twice = base64.b64encode(base64.b64encode(b"console's secret")).decode()
                push("rps:customData1:updated", {"customData1": twice})
                console.offer()
            return self.reply({})
        if path.path.endswith(f"/{ROOM}/sessionMessage"):
            to = body["to"][0]
            expect(to["accountId"] == str(ACCOUNT) and body["channel"] == "remote_play:1", "a message's address")
            head, said = body["payload"].split("body=", 1)
            expect(head == "ver=1.0, type=text, ", "a message's head")
            self.reply({})
            if to["deviceUniqueId"] == DUID:
                console.heard(json.loads(said))
            return
        wrong.append("an unknown request: " + path.path)
        self.reply({}, 404)

    do_GET = do_POST = do_DELETE = any


class Line(http.server.BaseHTTPRequestHandler):
    """The WebSocket for notices. Like Sony's, it leaves out the intermediate certificate."""
    protocol_version = "HTTP/1.1"

    def log_message(self, *_):
        pass

    def do_GET(self):
        h = self.headers
        expect(self.path == "/np/pushNotification" and h["Sec-WebSocket-Protocol"] == "np-pushpacket" and h["Authorization"] == "Bearer token-2"
               and h["X-PSN-APP-TYPE"] == "REMOTE_PLAY" and h["X-PSN-PROTOCOL-VERSION"] == "2.1", f"asking for notices: {h}")
        key = hashlib.sha1((h["Sec-WebSocket-Key"] + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11").encode()).digest()
        self.send_response(101)
        for field, value in (("Upgrade", "websocket"), ("Connection", "Upgrade"), ("Sec-WebSocket-Accept", base64.b64encode(key).decode()),
                             ("Sec-WebSocket-Protocol", "np-pushpacket")):
            self.send_header(field, value)
        self.end_headers()
        self.close_connection = True
        try:
            while True:
                try:
                    data = json.dumps(notices.get(timeout=.5)).encode()
                except queue.Empty:
                    data = b"{}"
                half = len(data) // 2  # in two parts, as a server may
                for first, part in ((0x01, data[:half]), (0x80, data[half:])):
                    size = bytes([len(part)]) if len(part) < 126 else b"\x7e" + len(part).to_bytes(2, "big")
                    self.wfile.write(bytes([first]) + size + part)
                self.wfile.flush()
        except OSError:
            pass


def serve(handler, folder=None):
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), handler)
    server.daemon_threads = True
    server.handle_error = lambda *_: None  # being refused is a part of the test
    if folder:
        secure = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        secure.load_cert_chain(folder + "/leaf.pem", folder + "/leaf.key")
        server.socket = secure.wrap_socket(server.socket, server_side=True, do_handshake_on_connect=False)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    return str(server.server_port)


ports = {"{http}": serve(Web), "{notices}": serve(Line, sys.argv[1])}
result = subprocess.run([ports.get(a, a) for a in sys.argv[2:]], timeout=180).returncode
print("the console heard:", " ".join(seen))
expect(seen.count("ACCEPT") == 2 and "TERMINATE" in seen and "DELETE" in seen, "the whole conversation")
for w in wrong:
    print("WRONG:", w)
sys.exit(1 if result or wrong else 0)
