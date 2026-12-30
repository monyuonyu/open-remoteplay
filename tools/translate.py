#!/usr/bin/env python3
"""translations/*.json（英語の文 → 訳）から、各機種の言葉のファイルを作る。

  tools/translate.py          作り直す
  tools/translate.py --check  抜け・余り・差し込みの違いと、作り直し忘れを調べる（CI 用）
"""
import json, re, sys
import phrases
from phrases import ROOT, plain

LANGUAGES = ["zh-Hans", "zh-Hant", "ko", "de", "fr", "es", "pt-BR", "it"]  # 日本語は各機種のソースにある
KEYS = phrases.keys()
WORDS = {l: json.loads((ROOT / f"translations/{l}.json").read_text()) for l in LANGUAGES}
MADE = {}


def look(language, english):
    """英語の文（どの機種の書き方でも）の訳。差し込みは {1} のまま。無ければ None"""
    key = plain(english)
    if m := re.fullmatch(r"Up to (\d+) Mbps", key):
        return WORDS[language]["Up to {1} Mbps"].replace("{1}", m[1])
    return WORDS[language].get(key)


def problems():
    for l in LANGUAGES:
        w = WORDS[l]
        yield from (f"{l}: 訳がない: {k}" for k in KEYS if not w.get(k))
        yield from (f"{l}: もう使っていない: {k}" for k in w if k not in KEYS)
        for k, t in w.items():
            if sorted(re.findall(r"\{\d\}", k)) != sorted(re.findall(r"\{\d\}", t)):
                yield f"{l}: 差し込みが違う: {k}"
            if k.count("\\n") != t.count("\\n") or (k[-1:] == " ") != (t[-1:] == " ") or (k[:1] == " ") != (t[:1] == " "):
                yield f"{l}: 改行か端の空白が違う: {k}"
            if '"' in t or "%" in t or "`" in t:
                yield f"{l}: 使えない記号がある: {k}"


def native():
    """C++: say() が英語の文で引く表。printf の %d などは、元の文と同じ書き方に戻す"""
    out = ["// Made by tools/translate.py from translations/. Don't change it here.\n"]
    for english in sorted(phrases.cpp()):
        texts = [look(l, english) for l in LANGUAGES]
        if None in texts:
            continue
        marks = re.findall(r"%[@sd]", english)
        for n, mark in enumerate(marks, 1):
            texts = [t.replace("{%d}" % n, mark) for t in texts]
        out.append('{"%s", {%s}},\n' % (english, ", ".join('"%s"' % t for t in texts)))
    MADE["core/src/translations.inc"] = "".join(out)


# iPhone が許可を求めるときに出す、理由の文
LOCAL_NETWORK = {
    "zh-Hans": "用于在您的网络中寻找 PS5 并接收画面。",
    "zh-Hant": "用於在您的網路中尋找 PS5 並接收畫面。",
    "ko": "네트워크에서 PS5를 찾고 영상을 받기 위해 사용합니다.",
    "de": "Um die PS5 in deinem Netzwerk zu finden und ihr Bild zu empfangen.",
    "fr": "Pour trouver la PS5 sur votre réseau et recevoir son image.",
    "es": "Para encontrar la PS5 en tu red y recibir su imagen.",
    "pt-BR": "Para encontrar o PS5 na sua rede e receber a imagem.",
    "it": "Per trovare la PS5 sulla tua rete e riceverne l’immagine.",
}


def in_form_of(original, text):
    """訳の {1} を、元の文の書き方（%1$s・%@・%d）に戻す"""
    for n, m in enumerate(re.finditer(r"%(?:(\d)\$)?[@sd]", original), 1):
        text = text.replace("{%s}" % (m[1] or n), m[0])
    return text


def ios():
    for l in LANGUAGES:
        lines = ["/* Made by tools/translate.py from translations/. Don't change it here. */\n"]
        lines += ['"%s" = "%s";\n' % (e, in_form_of(e, look(l, e))) for e in sorted(phrases.ios()) if look(l, e)]
        MADE[f"ios/src/{l}.lproj/Localizable.strings"] = "".join(lines)
        MADE[f"ios/src/{l}.lproj/InfoPlist.strings"] = 'NSLocalNetworkUsageDescription = "%s";\n' % LOCAL_NETWORK[l]


def android():
    folders = {"zh-Hans": "values-b+zh+Hans", "zh-Hant": "values-b+zh+Hant", "pt-BR": "values-pt"}
    for l in LANGUAGES:
        out = ['<?xml version="1.0" encoding="utf-8"?>\n<!-- Made by tools/translate.py from translations/. Don\'t change it here. -->\n<resources>\n',
               f'    <string name="language">{l}</string>\n']
        for name, english in phrases.android().items():
            text = in_form_of(english, look(l, english) or plain(english) if look(l, english) else english)
            out.append('    <string name="%s">%s</string>\n' % (name, re.sub(r"(?<!\\\\)'", "\\\\'", text)))
        MADE[f"android/app/src/main/res/{folders.get(l, 'values-' + l)}/strings.xml"] = "".join(out) + "</resources>\n"


def tv():
    out = ["// Made by tools/translate.py from translations/. Don't change it here.\nimport type {Words} from './words';\n\n",
           "export const translations: Record<string, Words> = {\n"]
    for l in LANGUAGES:
        out.append(f"  '{l}': {{\n")
        for name, english in phrases.tv().items():
            text = (look(l, english) or english).replace("\\", "\\\\").replace("'", "\\'")
            out.append(f"    {name}: (name: string) => `{text.replace('{1}', '${name}')}`,\n" if "{name}" in english
                       else f"    {name}: '{text}',\n")
        out.append("  },\n")
    MADE["app/src/translations.ts"] = "".join(out) + "};\n"


def main():
    wrong = list(problems())
    if any("訳がない" in w for w in wrong) and "--check" not in sys.argv:
        print("\n".join(wrong))
        return True
    native()
    ios()
    android()
    tv()
    for name, text in MADE.items():
        path = ROOT / name
        if "--check" in sys.argv:
            if not path.exists() or path.read_text() != text:
                wrong.append(f"古い: {name}（tools/translate.py を動かす）")
        else:
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(text)
    print("\n".join(wrong) or f"{len(KEYS)} 文、{len(LANGUAGES) + 2} 言語")
    return bool(wrong)


if __name__ == "__main__":
    sys.exit(main())
