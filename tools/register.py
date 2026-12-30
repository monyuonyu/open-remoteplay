#!/usr/bin/env python3
"""PS5 に登録し、鍵を ~/.config/open-remoteplay/console.json に残す。鍵は表示しない。

使い方: echo 12345678 | tools/register.py 192.0.2.25
"""
import base64, json, os, pathlib, subprocess, sys

home = pathlib.Path.home() / ".config/open-remoteplay"
root = pathlib.Path(__file__).resolve().parent.parent
account = base64.b64decode(json.loads((home / "account.json").read_text())["psn_account_id"]).hex()
run = subprocess.run([root / "build/asan/rp-register", sys.argv[1]],
                     input=f"{account}\n{sys.stdin.readline().strip()}\n", text=True, stdout=subprocess.PIPE)
if run.returncode:
    sys.exit(run.returncode)
data = json.loads(run.stdout) | {"address": sys.argv[1]}
out = home / "console.json"
if out.exists():
    out.replace(home / "console.json.old")
with open(os.open(out, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600), "w") as f:
    json.dump(data, f)
print(f"鍵を {out} に保存しました")
