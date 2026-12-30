#!/usr/bin/env python3
"""PSN に仲立ちを頼んで PS5 を呼び出し、PS5 が自分の番地を知らせてくるところまで確かめる。

先に tools/psn_account_id.py --anywhere でサインインしておく。番地・番号・鍵は表示しない。
手順は docs/01-from-anywhere.md の段階2。
"""
import base64, json, os, pathlib, re, secrets, socket, ssl, sys, time, urllib.parse, urllib.request, uuid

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


def call(token, duid, notices, web=WEB):
    """PS5 を部屋に呼ぶ。(部屋の番号, PS5 の申し出) を返す。"""
    made = fetch(f"{web}/sessionManager/v1/remotePlaySessions", token, {"remotePlaySessions": [{"members": [
        {"accountId": "me", "deviceUniqueId": "me", "platform": "me", "pushContexts": [{"pushContextId": str(uuid.uuid4())}]}]}]})
    room = made["remotePlaySessions"][0]
    session, account = room["sessionId"], int(room["members"][0]["accountId"])
    say("部屋ができました")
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
            elif kind.endswith("rps:sessionMessage:created"):
                text = json.dumps(data).replace("\\", "")
                if re.search(r'"action": ?"OFFER"', text):
                    offer = text
                    say("PS5 の番地の候補: " + "、".join(re.findall(r'"type": ?"(\w+)"', text)))
        return session, offer
    finally:
        fetch(f"{web}/sessionManager/v1/remotePlaySessions/{session}/members/me", token, method="DELETE",
              headers={"X-PSN-SESSION-MANAGER-SESSION-IDS": session})
        say("部屋を片付けました")


if __name__ == "__main__":
    token, consoles = access_token()
    say(f"通信用の鍵をもらいました。PS5 は {len(consoles)} 台")
    host = fetch(PUSH, token)["fqdn"]
    notices = Notices(host, token)
    say("知らせの窓口につながりました")
    sys.exit(0 if call(token, consoles[0]["duid"], notices)[1] else 1)
