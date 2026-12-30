"""配布物に入れる文書のために、リポジトリの中を指すリンクを GitHub の番地に直して出す。"""
import pathlib, re, sys

HOME = "https://github.com/monyuonyu/open-remoteplay"
root = pathlib.Path(__file__).resolve().parent.parent


def link(m):
    path, _, part = m[2].partition("#")
    if not path or re.match(r"[a-z]+:", path):
        return m[0]
    if not (root / path).exists():
        sys.exit(f"{sys.argv[1]}: {path} がない")
    return f"{m[1]}{HOME}/{'raw' if m[0].startswith('!') else 'blob'}/main/{path}{'#' + part if part else ''})"


sys.stdout.reconfigure(encoding="utf-8", newline="\n")
print(re.sub(r"(!?\[[^\]]*\]\()([^)\s]+)\)", link, (root / sys.argv[1]).read_text(encoding="utf-8")), end="")
