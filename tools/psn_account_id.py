#!/usr/bin/env python3
"""PSN のアカウント ID を1度だけ調べ、~/.config/open-remoteplay/account.json に残す。

この機体の中だけのページを開き、サインイン後の URL を貼ってもらう。
パスワードは扱わない。途中の鍵は保存も表示もしない。

--anywhere を付けると、外から遊ぶための許可ももらう。PS5 との仲立ちを頼み続けるのに要るので、
このときだけは更新用の鍵を psn.json（本人だけが読める）に残し、登録済みの PS5 の一覧を確かめる。
"""
import base64, html, http.server, json, os, pathlib, secrets, sys, urllib.error, urllib.parse, urllib.request

# PS Remote Play（Windows 版）の値。公開されている chiaki-ng の道具と同じ。
CLIENT = "ba495a24-818c-472b-b12d-ff231c1b5745:mvaiZkRsAsI1IBkY"
REDIRECT = "https://remoteplay.dl.playstation.net/remoteplay/redirect"
AUTH = "https://auth.api.sonyentertainmentnetwork.com/2.0/oauth"
ANYWHERE = "--anywhere" in sys.argv[1:]
SCOPE = "psn:clientapp" + (" referenceDataService:countryConfig.read pushNotification:webSocket.desktop.connect"
                           " sessionManager:remotePlaySession.system.update" if ANYWHERE else "")
CONSOLES = ("https://web.np.playstation.com/api/cloudAssistedNavigation/v2/users/me/clients"
            "?platform=PS5&includeFields=device&limit=10&offset=0")
OUT = pathlib.Path.home() / ".config/open-remoteplay/account.json"
PSN = OUT.with_name("psn.json")
# この端末の番号。サインインのときに渡さないと、あとで知らせの窓口に断られる。2度目からも同じものを使う。
DEVICE = (json.loads(PSN.read_text()).get("device") if PSN.exists() else None) or "0000000700410080" + secrets.token_hex(16)
LOGIN = f"{AUTH}/authorize?" + urllib.parse.urlencode({
    "service_entity": "urn:service-entity:psn", "response_type": "code",
    "client_id": CLIENT.split(":")[0], "redirect_uri": REDIRECT, "scope": SCOPE,
    "request_locale": "ja_JP", "ui": "pr", "service_logo": "ps", "layout_type": "popup",
    "smcid": "remoteplay", "prompt": "always", "PlatformPrivacyWs1": "minimal", **({"duid": DEVICE} if ANYWHERE else {})})
PATH = "/" + secrets.token_urlsafe(16)


def call(url, data=None):
    basic = base64.b64encode(CLIENT.encode()).decode()
    request = urllib.request.Request(url, data, {"Authorization": f"Basic {basic}"})
    with urllib.request.urlopen(request, timeout=20) as reply:
        return json.load(reply)


def keep(path, values):
    path.parent.mkdir(parents=True, exist_ok=True)
    with open(os.open(path, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600), "w") as f:
        json.dump(values, f)


def consoles(token):
    """[(名前, リモートプレイが有効か, 番号)]"""
    request = urllib.request.Request(CONSOLES, headers={"Authorization": f"Bearer {token}"})
    with urllib.request.urlopen(request, timeout=20) as reply:
        found = json.load(reply)["clients"]
    return [(c["device"]["name"], "remotePlay" in c["device"].get("enabledFeatures", []), c["duid"]) for c in found]


def account_id(pasted):
    url = urllib.parse.urlsplit(pasted.strip())
    if f"{url.scheme}://{url.netloc}{url.path}" != REDIRECT:
        raise ValueError("サインイン後の URL ではないようです")
    code = urllib.parse.parse_qs(url.query).get("code", [""])[0]
    if not code:
        raise ValueError("URL に code がありません")
    given = call(f"{AUTH}/token", urllib.parse.urlencode({
        "grant_type": "authorization_code", "code": code, "scope": SCOPE,
        "redirect_uri": REDIRECT}).encode())
    token = given["access_token"]
    if ANYWHERE:
        found = consoles(token)
        try:
            import psn_call
            psn_call.Notices(psn_call.fetch(psn_call.PUSH, token)["fqdn"], token).s.close()
            print("知らせの窓口: つながった", flush=True)
        except OSError as e:
            print(f"知らせの窓口: {e}", flush=True)
        for name, enabled, _ in found:
            print(f"PS5: {name}（リモートプレイ {'有効' if enabled else '無効'}）", flush=True)
        keep(PSN, {"refresh_token": given["refresh_token"], "device": DEVICE,
                   "consoles": [{"name": n, "duid": d} for n, e, d in found if e]})
    info = call(f"{AUTH}/token/" + urllib.parse.quote(token, safe=""))
    return base64.b64encode(int(info["user_id"]).to_bytes(8, "little")).decode()


class Page(http.server.BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def show(self, body, status=200):
        data = f"<!doctype html><meta charset=utf-8><title>PSN の ID</title><body style='font:18px sans-serif;max-width:44em;margin:3em auto'>{body}".encode()
        self.send_response(status)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(data)

    def form(self, note=""):
        self.show(f"""<h2>PSN のアカウント ID を調べる</h2>{note}
<ol><li><a href="{html.escape(LOGIN)}" target=_blank rel=noreferrer>PSN のサインイン画面を開く</a>
<li>サインインが終わり「redirect」とだけ出たら、アドレス欄の URL を全部コピー
<li>ここに貼って送る</ol>
<form method=post><input name=url type=password autocomplete=off style='width:100%;font:inherit' autofocus>
<p><button style='font:inherit'>ID を調べる</button></form>""")

    def do_GET(self):
        self.form() if self.path == PATH else self.show("ありません", 404)

    def do_POST(self):
        size = int(self.headers.get("Content-Length", 0))
        if self.path != PATH or size > 10000:
            return self.show("ありません", 404)
        fields = urllib.parse.parse_qs(self.rfile.read(size).decode())
        try:
            value = account_id(fields.get("url", [""])[0])
        except urllib.error.HTTPError as e:
            print(f"失敗: ソニーの返事 {e.code}", flush=True)
            return self.form(f"<p><b>ソニー側で断られました（{e.code}）。サインインからやり直してください。</b>")
        except (ValueError, KeyError, OSError) as e:
            print(f"失敗: {type(e).__name__}", flush=True)
            return self.form(f"<p><b>{html.escape(str(e))}</b>")
        keep(OUT, {"psn_account_id": value})
        self.show("<h2>できました</h2>このページは閉じて大丈夫です。")
        print("保存しました", flush=True)
        self.server.done = True


if __name__ == "__main__":
    server = http.server.HTTPServer(("127.0.0.1", 0), Page)
    server.done = False
    print(f"http://127.0.0.1:{server.server_port}{PATH}", flush=True)
    while not server.done:
        server.handle_request()
