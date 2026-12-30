#!/usr/bin/env python3
"""Sees that everything the app says has its Japanese words, and that none are left over."""
import pathlib, re, sys

src = pathlib.Path(__file__).resolve().parent.parent / "src"
words = r'"((?:[^"\\]|\\.)*)"'
said = {w for f in src.glob("*.swift") for w in re.findall(r"\bsay\(" + words, f.read_text())}
lines = (src / "ja.lproj/Localizable.strings").read_text()
known = dict(re.findall(rf"^{words} = {words};$", lines, re.M))
wrong = [f"missing: {w}" for w in sorted(said - known.keys())] + [f"unused: {w}" for w in sorted(known.keys() - said)]
wrong += [f"other values: {k}" for k, v in known.items() if re.findall(r"%[@d]", k) != re.findall(r"%[@d]", v)]
wrong += [f"not a pair: {l}" for l in lines.splitlines() if l.startswith('"') and not re.fullmatch(rf"{words} = {words};", l)]
print("\n".join(wrong) or f"{len(said)} phrases, all in both languages")
sys.exit(bool(wrong))
