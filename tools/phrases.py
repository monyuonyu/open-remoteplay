"""画面の言葉（英語の文）を、全機種のソースから集める。translate.py が使う。"""
import pathlib, re

ROOT = pathlib.Path(__file__).resolve().parent.parent
ONE = r'"(?:[^"\\]|\\.)*"'
MANY = rf"{ONE}(?:\s*{ONE})*"


def join(literals):
    return "".join(s[1:-1] for s in re.findall(ONE, literals))


def cpp():
    """core・desktop・native: say("英語", "日本語")。画質の表だけは say を通さず並べてある。"""
    out = {}
    for folder in ("core/src", "desktop/src", "native/vega"):
        for f in sorted((ROOT / folder).glob("*.cpp")) + sorted((ROOT / folder).glob("*.h")):
            text = f.read_text()
            for m in re.finditer(rf"\bsay\(\s*({MANY})\s*,\s*({MANY})\s*\)", text):
                out[join(m[1])] = join(m[2])
            for m in re.finditer(rf"^\s*\{{[\w:]+, ({ONE}), ({ONE}), ({ONE}), ({ONE})\}},$", text, re.M):
                out[join(m[1])], out[join(m[3])] = join(m[2]), join(m[4])
    return out


def ios():
    return dict(re.findall(r'^"((?:[^"\\]|\\.)*)" = "((?:[^"\\]|\\.)*)";$',
                           (ROOT / "ios/src/ja.lproj/Localizable.strings").read_text(), re.M))


def android(folder="values"):
    text = (ROOT / f"android/app/src/main/res/{folder}/strings.xml").read_text()
    return {k: v for k, a, v in re.findall(r'<string name="(\w+)"([^>]*)>(.*?)</string>', text, re.S)
            if "translatable" not in a and k != "language"}


def tv():
    """app/src/words.ts の en の中身。名前 → 英語"""
    text = (ROOT / "app/src/words.ts").read_text()
    body = text[text.index("const en = {"):text.index("};")]
    found = re.findall(r"^  (\w+):\s*(?:\((\w+): string\) => `(.*?)`|'((?:[^'\\]|\\.)*)'|\"((?:[^\"\\]|\\.)*)\"),$", body, re.M | re.S)
    return {k: t.replace("${%s}" % a, "{name}") if a else (s.replace("\\'", "'") or d) for k, a, t, s, d in found}


def everything():
    return sorted({*cpp(), *ios(), *android().values(), *tv().values()})


def plain(text):
    """機種ごとの書き方の違いを除いた形。差し込む所は {1} {2} にそろえる。"""
    text = text.replace("\\'", "'").replace('\\"', '"')
    count = iter(range(1, 9))
    return re.sub(r"%(?:(\d)\$)?[@sd]|\{name\}", lambda m: "{%s}" % (m[1] or next(count)), text)


def keys():
    """訳す文。記号や数字だけのもの、数だけが違うもの（Up to 8 Mbps）は除く。"""
    found = {re.sub(r"^Up to \d+ Mbps$", "Up to {1} Mbps", plain(t)) for t in everything()}
    return sorted(t for t in found if re.search("[A-Za-z]", re.sub(r"\{\d\}", "", t)))
