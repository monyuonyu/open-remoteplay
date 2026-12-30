#!/usr/bin/env python3
"""この機体で登録した鍵を Fire TV のアプリへ渡す。

鍵入りのパッケージを一度だけ作って入れ、開いて取り込ませてから、鍵のないものに入れ替える。
使い方: tools/setup_tv.py [autoplay] [drop=30]
開発用: autoplay は開いたらすぐ接続する。drop はパケットを30個に1個わざと捨てる。
"""
import base64, json, os, pathlib, signal, subprocess, sys, time

home = pathlib.Path.home() / ".config/open-remoteplay"
console = json.loads((home / "console.json").read_text())
account = base64.b64decode(json.loads((home / "account.json").read_text())["psn_account_id"])
fields = {"account": account.hex(), "address": console["address"], "name": console.get("name", "PS5"),
          "mac": console["mac"], "regist-key": console["regist_key"], "session-key": console["session_key"]}
for option in sys.argv[1:]:
    name, _, value = option.partition("=")
    fields[name] = value or "1"
root = pathlib.Path(__file__).resolve().parent.parent
setup = root / "app/assets/raw/setup"
steps = lambda *names: subprocess.run([root / "tools/tv.sh", *names], check=True)
signal.signal(signal.SIGTERM, lambda *_: sys.exit(1))  # 途中で止められても後始末をする
setup.parent.mkdir(parents=True, exist_ok=True)
try:
    with open(os.open(setup, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600), "w") as f:
        f.write("".join(f"{k}: {v}\n" for k, v in fields.items()))
    setup.chmod(0o644)
    steps("app", "install", "run")
    time.sleep(8)
finally:
    # ビルドの控えにも残さない。残ると次のパッケージに鍵が入る
    for old in [setup, *root.glob("app/build/**/setup"), *root.glob("app/build/**/*.vpkg")]:
        old.unlink(missing_ok=True)
steps("app", "install", "run")
