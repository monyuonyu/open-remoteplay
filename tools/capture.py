#!/usr/bin/env python3
"""PS5 につないで映像を受け取り、ファイルに書く。例: tools/capture.py 10 /tmp/x.h264 h264 1080 60"""
import json, os, pathlib, subprocess, sys

root = pathlib.Path(__file__).resolve().parent.parent
c = json.loads((pathlib.Path.home() / ".config/open-remoteplay/console.json").read_text())
sys.exit(subprocess.run([root / os.environ.get("BUILD", "build/coretest") / "rp-capture", os.environ.get("ADDRESS", c["address"]), *sys.argv[1:]],
                        input=f"{c['regist_key']}\n{c['session_key']}\n", text=True).returncode)
