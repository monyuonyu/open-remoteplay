#!/usr/bin/env python3
"""PSN に仲立ちを頼んで PS5 を呼び出し、直接の道を開けて、制御の窓口が返事をするところまで確かめる。

先に tools/psn_account_id.py --anywhere でサインインしておく。番地・番号・鍵は表示しない。
--play 秒 を付けると、続けて本体（rp-capture）で遊び始め、映像を build/far.h265 に書く。
手順は docs/01-from-anywhere.md の段階2〜4。
"""
import base64, json, os, pathlib, re, secrets, select, socket, ssl, subprocess, sys, time, urllib.parse, urllib.request, uuid

FILE = pathlib.Path.home() / ".config/open-remoteplay/psn.json"
CLIENT = "ba495a24-818c-472b-b12d-ff231c1b5745:mvaiZkRsAsI1IBkY"  # PS Remote Play（Windows 版）
AUTH = "https://auth.api.sonyentertainmentnetwork.com/2.0/oauth"
PUSH = "https://mobile-pushcl.np.communication.playstation.net/np/serveraddr?version=2.1&fields=keepAliveStatus&keepAliveStatusType=3"
WEB = "https://web.np.playstation.com/api"
REDIRECT = "https://remoteplay.dl.playstation.net/remoteplay/redirect"
SCOPE = ("psn:clientapp referenceDataService:countryConfig.read pushNotification:webSocket.desktop.connect"
         " sessionManager:remotePlaySession.system.update")
begin = time.monotonic()


def say(text):
    print(f"{time.monotonic() - begin:6.2f} {text}", flush=True)


def fetch(url, token, body=None, method=None, headers=None):
    h = {"Authorization": f"Bearer {token}", "User-Agent": "RpNetHttpUtilImpl", **(headers or {})}
    if isinstance(body, dict):
        body = json.dumps(body, separators=(",", ":")).encode()
        h["Content-Type"] = "application/json; charset=utf-8"
    with urllib.request.urlopen(urllib.request.Request(url, body, h, method=method), timeout=15) as reply:
        text = reply.read()
    return json.loads(text) if text.strip() else {}


def access_token():
    saved = json.loads(FILE.read_text())
    basic = base64.b64encode(CLIENT.encode()).decode()
    form = urllib.parse.urlencode({"grant_type": "refresh_token", "refresh_token": saved["refresh_token"],
                                   "scope": SCOPE, "redirect_uri": REDIRECT}).encode()
    given = fetch(f"{AUTH}/token", "", form, headers={"Authorization": f"Basic {basic}"})
    if given.get("refresh_token", saved["refresh_token"]) != saved["refresh_token"]:
        saved["refresh_token"] = given["refresh_token"]
        new = FILE.with_suffix(".new")
        with open(os.open(new, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600), "w") as f:
            json.dump(saved, f)
        new.replace(FILE)
    return given["access_token"], saved["consoles"]


class Notices:
    """ソニーからの知らせを受ける WebSocket。要る分だけ。"""
    def __init__(self, host, token, port=443, secure=True):
        s = socket.create_connection((host, port), timeout=15)
        if secure:
            # 窓口は途中の証明書を送ってこない。発行元が公開しているものを足す。大元までの確認はいつも通り行う。
            trust = ssl.create_default_context()
            trust.verify_flags &= ~ssl.VERIFY_X509_PARTIAL_CHAIN
            trust.load_verify_locations(pathlib.Path(__file__).parent / "certs/comodo-rsa-dv.pem")
            trust.set_alpn_protocols(["http/1.1"])
            s = trust.wrap_socket(s, server_hostname=host)
        self.s = s
        lines = ["GET /np/pushNotification HTTP/1.1", f"Host: {host}", "Accept: */*", "Upgrade: websocket", "Connection: Upgrade",
                 "Sec-WebSocket-Version: 13", "Sec-WebSocket-Key: " + base64.b64encode(secrets.token_bytes(16)).decode(),
                 "Sec-WebSocket-Protocol: np-pushpacket", f"Authorization: Bearer {token}", "User-Agent: WebSocket++/0.8.2",
                 "X-PSN-APP-TYPE: REMOTE_PLAY", "X-PSN-APP-VER: RemotePlay/1.0", "X-PSN-KEEP-ALIVE-STATUS-TYPE: 3",
                 "X-PSN-OS-VER: Windows/10.0", "X-PSN-PROTOCOL-VERSION: 2.1", "X-PSN-RECONNECTION: false"]
        self.s.sendall("\r\n".join(lines + ["", ""]).encode())
        self.data, self.text, self.pinged = b"", b"", time.monotonic()
        while b"\r\n\r\n" not in self.data:
            self.more(15)
        head, self.data = self.data.split(b"\r\n\r\n", 1)
        if b" 101 " not in head.split(b"\r\n")[0]:
            raise OSError("知らせの窓口に断られました: " + head.split(b"\r\n")[0].decode(errors="replace"))

    def more(self, wait):
        self.s.settimeout(wait)
        got = self.s.recv(65536)
        if not got:
            raise OSError("知らせの窓口が閉じました")
        self.data += got

    def send(self, kind, body=b""):
        mask = secrets.token_bytes(4)
        self.s.sendall(bytes([0x80 | kind, 0x80 | len(body)]) + mask + bytes(b ^ mask[i % 4] for i, b in enumerate(body)))

    def next(self, until):
        """次の知らせ。時間切れなら None。"""
        while True:
            d = self.data
            if len(d) >= 2:
                size, at = d[1] & 127, 2
                if size >= 126:
                    n = 2 if size == 126 else 8
                    size, at = (int.from_bytes(d[2:2 + n], "big") if len(d) >= 2 + n else 1 << 40), 2 + n
                if len(d) >= at + size:
                    kind, last, body = d[0] & 15, d[0] & 128, d[at:at + size]
                    self.data = d[at + size:]
                    if kind == 9:
                        self.send(10, body[:125])
                    elif kind == 8:
                        raise OSError("知らせの窓口が閉じました")
                    elif kind in (0, 1, 2):
                        self.text += body
                        if last:
                            text, self.text = self.text, b""
                            return json.loads(text)
                    continue
            now = time.monotonic()
            if now >= until:
                return None
            if now > self.pinged + 5:
                self.send(9)
                self.pinged = now
            try:
                self.more(min(until - now, 5) + .01)
            except (TimeoutError, socket.timeout):
                pass


def endpoint_seen_outside(udp):
    """自分が外からどう見えるか。STUN に聞く。"""
    for server in (("stun.l.google.com", 19302), ("stun.cloudflare.com", 3478)):
        number = secrets.token_bytes(12)
        try:
            to = socket.getaddrinfo(*server, socket.AF_INET, socket.SOCK_DGRAM)[0][4]
            udp.sendto(b"\0\1\0\0\x21\x12\xa4\x42" + number, to)
            udp.settimeout(2)
            p = udp.recv(1500)
        except OSError:
            continue
        at = 20
        while p[8:20] == number and at + 12 <= len(p):
            kind, size = int.from_bytes(p[at:at + 2], "big"), int.from_bytes(p[at + 2:at + 4], "big")
            if kind == 0x20 and p[at + 5] == 1:
                port = int.from_bytes(p[at + 6:at + 8], "big") ^ 0x2112
                return socket.inet_ntoa(bytes(a ^ b for a, b in zip(p[at + 8:at + 12], b"\x21\x12\xa4\x42"))), port
            at += 4 + (size + 3) // 4 * 4
    return None


class Room:
    """部屋の中での伝言。"""
    def __init__(self, token, session, account, duid, notices, web):
        self.token, self.session, self.account, self.duid, self.notices, self.web = token, session, account, duid, notices, web
        self.waiting, self.used = [], set()
        self.name, self.number = secrets.token_bytes(20), secrets.randbelow(0x7fff) + 1  # 2本目の道でも同じものを名乗る

    def read(self, notice):
        """知らせが伝言なら (種類, 番号, 中身) をためる。"""
        if not notice.get("dataType", "").endswith("rps:sessionMessage:created"):
            return
        body = notice["body"]["data"]["sessionMessage"]["payload"].split("body=", 1)[1]
        body = json.loads(re.sub(r'"localPeerAddr":(?=[,}])', '"localPeerAddr":{}', body))  # 空のとき値が無い
        self.waiting.append((body["action"], body["reqId"], body.get("connRequest") or {}))

    def new_offer(self):
        """まだ使っていない申し出。PS5 は同じものを何度も送ってくるので、使ったものは受け取ったとだけ答える。"""
        while m := self.take("OFFER"):
            mark = (m[2]["sid"], tuple(sorted((c["addr"], c["port"]) for c in m[2]["candidate"])))
            if mark not in self.used:
                self.used.add(mark)
                say(f"新しい申し出 {m[1]}（{len(self.used)} 本目）")
                return m
            say(f"前と同じ申し出 {m[1]}")
            self.send("RESULT", m[1], {})
        return None

    def take(self, action):
        for i, m in enumerate(self.waiting):
            if m[0] == action:
                return self.waiting.pop(i)
        return None

    def send(self, action, number, request):
        body = json.dumps({"action": action, "reqId": number, "error": 0, "connRequest": request}, separators=(",", ":"))
        fetch(f"{self.web}/sessionManager/v1/remotePlaySessions/{self.session}/sessionMessage", self.token, {
            "channel": "remote_play:1", "payload": "ver=1.0, type=text, body=" + body,
            "to": [{"accountId": str(self.account), "deviceUniqueId": self.duid, "platform": "PS5"}]})


def open_path(room, offer, udp, first_number):
    """直接の道を開ける。(PS5 の番地, 合図への返事のしかた) を返す。"""
    _, number, theirs = offer
    room.send("RESULT", number, {})
    outside = endpoint_seen_outside(udp)
    say("自分の外側の番地: " + ("分かった" if outside else "分からない"))
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        s.connect(("192.0.2.1", 9))  # 送りはしない。どの口から出るかを見るだけ
        inside = s.getsockname()[0], udp.getsockname()[1]
    me, sid = room.name, room.number
    peer, their_sid = base64.b64decode(theirs["localHashedId"]), theirs["sid"]

    def place(kind, at):
        return {"type": kind, "addr": at[0], "mappedAddr": "0.0.0.0", "port": at[1], "mappedPort": 0}

    def request(nat, places, name):
        return {"sid": sid, "peerSid": their_sid, "skey": base64.b64encode(bytes(16)).decode(), "natType": nat,
                "candidate": places, "defaultRouteMacAddr": "",
                "localPeerAddr": {"accountId": str(room.account), "platform": "REMOTE_PLAY"}, "localHashedId": name}

    room.send("OFFER", first_number, request(2, ([place("STATIC", outside)] if outside else []) + [place("LOCAL", inside)],
                                  base64.b64encode(me).decode()))
    say("自分の番地を伝えました")
    ids = sid.to_bytes(2, "big") + (their_sid & 0xffff).to_bytes(2, "big")
    knock = secrets.token_bytes(5)

    def answer(p, who):
        seen = bytes(a ^ b for a, b in zip(ids + ids[:2], socket.inet_aton(who[0]) + who[1].to_bytes(2, "big")))
        udp.sendto(b"\7\0\0\0" + me.ljust(32, b"\0") + peer.ljust(32, b"\0") + ids + b"\0\0\0" + p[75:80] + seen + b"\0\0", who)

    places = {(c["addr"], c["port"]): c for c in theirs["candidate"] if ":" not in c["addr"]}
    path = accepted = None
    heard, again, end, quiet = 0, 0.0, time.monotonic() + 20, None
    udp.settimeout(.02)
    while time.monotonic() < end and not (path and accepted and quiet and time.monotonic() > quiet):
        now = time.monotonic()
        if not path and now >= again:
            again = now + .25
            for at in places:
                try:
                    udp.sendto(b"\6\0\0\0" + me.ljust(32, b"\0") + peer.ljust(32, b"\0") + ids + b"\0\0\0" + knock + bytes(8), at)
                except OSError:
                    pass
        try:
            p, who = udp.recvfrom(1500)
        except (TimeoutError, socket.timeout):
            p = b""
        if len(p) == 88 and p[0] == 6:
            heard += 1
            answer(p, who)
        elif len(p) == 88 and p[0] == 7 and p[75:80] == knock and not path:
            path = who
            chosen = places.get(who) or place("STATIC", who)
            # こちらのどの番地と話すのかも入れる。空だと、PS5 は道を認めても、その上では返事をしない。
            home = chosen["type"] == "LOCAL" or who[0].startswith(("10.", "192.168."))
            chosen = {**chosen, **dict(zip(("mappedAddr", "mappedPort"), inside if home else outside or inside))}
            say(f"道が開きました（{chosen['type']}）")
            room.send("ACCEPT", first_number + 1, request(0, [chosen], ""))
            quiet = now + 1.5
        n = room.notices.next(time.monotonic() + .02)
        if n:
            room.read(n)
        while m := room.take("RESULT"):
            say(f"PS5 が伝言 {m[1]} を受け取りました")
        if not accepted and (m := room.take("ACCEPT")):
            accepted = True
            room.send("RESULT", m[1], {})
            say("PS5 も道を認めました")
    say(f"PS5 からの合図 {heard} 回")
    return path if path and accepted else None, answer


def new_socket():
    udp = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    udp.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 1 << 20)
    udp.bind(("0.0.0.0", 0))
    return udp


def play(room, first, second, at, secret, seconds):
    """本体に2つの口を渡して遊び始める。頼まれたら2本目の道を開ける。"""
    first.connect(at)
    root = pathlib.Path(__file__).resolve().parent.parent
    program = root / os.environ.get("BUILD", "build/unit") / "rp-capture"
    app = subprocess.Popen([program, at[0], str(seconds), root / "build/far.h265", "hevc", "720", "30"],
                           stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, pass_fds=(first.fileno(), second.fileno()),
                           env={**os.environ, "PATHS": f"{first.fileno()},{second.fileno()}", "KBPS": "2000", "EACH_SECOND": "1"})
    app.stdin.write(secret.hex() + "\n")
    app.stdin.flush()
    until = time.monotonic() + seconds + 60
    while app.poll() is None and time.monotonic() < until:
        n = room.notices.next(time.monotonic() + .1)
        if n:
            say("知らせ: " + n.get("dataType", "").rsplit("sys:", 1)[-1])
            room.read(n)
        if not select.select([app.stdout], [], [], 0)[0] or app.stdout.readline().strip() != "stream":
            continue
        say("本体が2本目の道を頼みました")
        offer, end = room.new_offer(), time.monotonic() + 20
        while not offer and time.monotonic() < end:
            if n := room.notices.next(time.monotonic() + .1):
                room.read(n)
            offer = room.new_offer()
        place, _ = open_path(room, offer, second, 3) if offer else (None, None)
        if place:
            second.connect(place)
        else:
            say("2本目の道が開きません" + ("" if offer else "（PS5 の申し出が来ない）"))
        app.stdin.write("open\n" if place else "no\n")
        app.stdin.flush()
    if app.poll() is None:
        app.terminate()
    return app.wait() == 0


def frame(kind, body):
    return (0xc000 | len(body) + 8).to_bytes(2, "big") + b"\x24\x4f\x24\x4f" + kind.to_bytes(2, "big") + body


def frames(p):
    """荷物の中の [(種類の頭, 中身)]。目印は確かめない: 返事にも同じものが付くとは限らない。"""
    out = []
    while len(p) >= 8 and 8 <= (size := int.from_bytes(p[:2], "big") & 0xfff) <= len(p):
        out.append((p[6], p[8:size]))
        p = p[size:]
    return out


def knock_control(udp, at, answer):
    """開いた道の上で、制御の窓口にあいさつし、リモートプレイを始めたいと頼むところまで。"""
    count = 0x1ff + secrets.randbelow(0x5e00)
    mine = b"\x0b\1\1\0\1\0" + secrets.token_bytes(4) + b"\5\x82"

    def ask(what, packet, wanted, tries=6):
        for _ in range(tries):
            udp.sendto(packet, at)
            end = time.monotonic() + 1
            while (left := end - time.monotonic()) > 0:
                udp.settimeout(left)
                try:
                    p, who = udp.recvfrom(1500)
                except OSError:
                    break
                if len(p) == 88 and p[0] == 6:
                    answer(p, who)
                    say("合図に返事をしました")
                    continue
                got = frames(p)
                say(f"届いた: {len(p)} バイト、頭 {p[:8].hex()}、種類 {[f'{k:02x}' for k, _ in got]}")
                for kind, body in got:
                    if wanted(kind):
                        return body
        say(f"{what}: 返事がありません")
        return None

    n = lambda v: (v & 0xffff).to_bytes(2, "big")
    first = ask("あいさつ", frame(0x8030, n(count) + mine), lambda k: k == 0xd0)
    if first is None:
        return False
    second = ask("合言葉", frame(0x9030, n(count + 1) + mine + first[8:]), lambda k: k == 0xa0)
    if second is None:
        return False
    theirs = int.from_bytes(second[:2], "big") + 1
    keys = json.loads(FILE.with_name("console.json").read_text())
    text = (f"GET /sie/ps5/rp/sess/init HTTP/1.1\r\nHost: {at[0]}:{at[1]}\r\nUser-Agent: remoteplay Windows\r\n"
            f"Connection: close\r\nContent-Length: 0\r\nRP-Registkey: {keys['regist_key'].encode().hex()}\r\nRp-Version: 1.0\r\n\r\n").encode()
    reply = ask("始めたいという頼み", frame(0x2030, n(count + 2) + n(theirs)) + frame(0x0230, n(count + 2) + text),
                lambda k: k & 15 in (2, 6))
    if reply is None:
        return False
    line = reply[reply.find(b"HTTP/"):].split(b"\r\n")[0] if b"HTTP/" in reply else b"?"
    why = re.search(rb"RP-Application-Reason: *(\w+)", reply)
    say("PS5 の答え: " + line.decode(errors="replace") + (f"（理由 {why[1].decode()}）" if why else ""))
    theirs = int.from_bytes(reply[:2], "big") + 1
    ask("終わりの合図", frame(0x2430, n(count + 3) + n(theirs) + b"\0\x92"), lambda k: k == 0xc0, 3)
    return b" 200 " in line


def call(token, duid, notices, web=WEB, seconds=0):
    """PS5 を部屋に呼び、道を開ける。制御の窓口が返事をしたら True。"""
    made = fetch(f"{web}/sessionManager/v1/remotePlaySessions", token, {"remotePlaySessions": [{"members": [
        {"accountId": "me", "deviceUniqueId": "me", "platform": "me", "pushContexts": [{"pushContextId": str(uuid.uuid4())}]}]}]})
    room = made["remotePlaySessions"][0]
    session, account = room["sessionId"], int(room["members"][0]["accountId"])
    say("部屋ができました")
    inbox = Room(token, session, account, duid, notices, web)
    try:
        data1, data2 = (base64.b64encode(secrets.token_bytes(16)).decode() for _ in range(2))
        first = json.dumps({"accountId": account, "roomId": 0, "sessionId": session, "clientType": "Windows",
                            "data1": data1, "data2": data2}, separators=(",", ":"))
        answer = fetch(f"{web}/cloudAssistedNavigation/v2/users/me/commands", token, {"commandDetail": {
            "commandType": "remotePlay", "duid": duid, "messageDestination": "SQS",
            "parameters": {"initialParams": first}, "platform": "PS5"}})
        say("PS5 を呼びました。返事の項目: " + ("、".join(sorted(answer)) or "なし"))
        joined = key = offer = None
        until = time.monotonic() + 40
        while not (joined and key and offer):
            n = notices.next(until)
            if n is None:
                say("時間切れ: " + "、".join(t for t, v in (("PS5 が来ない", joined), ("鍵の種が来ない", key), ("番地が来ない", offer)) if not v))
                break
            kind, data = n.get("dataType", ""), (n.get("body") or {}).get("data") or {}
            say("知らせ: " + kind.rsplit("sys:", 1)[-1])
            if kind.endswith("rps:members:created"):
                joined = joined or any(m.get("deviceUniqueId", "").lower() == duid.lower() for m in data.get("members", []))
            elif kind.endswith("rps:customData1:updated"):
                key = base64.b64decode(base64.b64decode(data["customData1"]))[:16]
            inbox.read(n)
            if not offer and (offer := inbox.new_offer()):
                say("PS5 の番地の候補: " + "、".join(c["type"] for c in offer[2]["candidate"]))
        if not (joined and key and offer):
            return False
        with new_socket() as first, new_socket() as second:
            at, answer = open_path(inbox, offer, first, 1)
            if not at:
                return False
            if not seconds:
                return knock_control(first, at, answer)
            secret = account.to_bytes(8, "little") + base64.b64decode(data1) + base64.b64decode(data2) + key
            return play(inbox, first, second, at, secret, seconds)
    finally:
        # 黙って抜けると、PS5 は2分以上「リモートプレイ中」のままで、ほかの機器が入れない。
        try:
            inbox.send("TERMINATE", 9, {})
        except OSError as e:
            say(f"やめると伝えられませんでした: {e}")
        fetch(f"{web}/sessionManager/v1/remotePlaySessions/{session}/members/me", token, method="DELETE",
              headers={"X-PSN-SESSION-MANAGER-SESSION-IDS": session})
        say("部屋を片付けました")


if __name__ == "__main__":
    token, consoles = access_token()
    say(f"通信用の鍵をもらいました。PS5 は {len(consoles)} 台")
    host = fetch(PUSH, token)["fqdn"]
    notices = Notices(host, token)
    say("知らせの窓口につながりました")
    seconds = int(sys.argv[sys.argv.index("--play") + 1]) if "--play" in sys.argv else 0
    sys.exit(0 if call(token, consoles[0]["duid"], notices, seconds=seconds) else 1)
