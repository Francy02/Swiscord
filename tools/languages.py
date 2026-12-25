#!/usr/bin/env python3
"""Puts the translations of languages/*.json into the program.

    python tools/languages.py           writes include/common/language_table.inc
    python tools/languages.py --check   only tells what is missing or wrong

The texts are the ones written as tr("...") in the code, in English. To add a
language, copy one of the files, translate the right side and run this. %1, %2
and %3 are names and numbers: they stay, in any order. A text that is missing
appears in English.
"""
from pathlib import Path
import json
import re
import sys

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "include/common/language_table.inc"
FOLDERS = ("common", "core", "include", "sysmodule", "ui/src", "app", "overlay")
CALL = re.compile(r'\btr\(\s*((?:"(?:[^"\\]|\\.)*"\s*)+)\)')
PIECE = re.compile(r'"((?:[^"\\]|\\.)*)"')
KEYBOARD = "qwertyuiop "


def used():
    found = set()
    for folder in FOLDERS:
        for path in sorted((ROOT / folder).rglob("*")):
            if path.suffix in (".cpp", ".hpp"):
                for call in CALL.findall(path.read_text(encoding="utf-8")):
                    found.add("".join(PIECE.findall(call)).replace('\\"', '"').replace("\\\\", "\\"))
    # The order of strcmp().
    return sorted(found, key=lambda text: text.encode())


def problems(name, texts, table):
    marks = lambda text: sorted(re.findall(r"%\d", text))
    for text in texts:
        value = table.get(text)
        if not value:
            yield f"{name}: missing: {text}"
        elif marks(value) != marks(text):
            yield f"{name}: %1 %2 %3 are not the same: {text}"
        elif text.count("|") != value.count("|"):
            yield f"{name}: twelve months are needed"
        elif text.startswith(KEYBOARD) and [len(row) for row in value.split(" ")] != [10] * 4:
            yield f"{name}: the keyboard has four rows of ten letters"
        elif value != value.strip() or "\n" in value:
            yield f"{name}: spaces around: {text}"
    for text in table:
        if text not in texts:
            yield f"{name}: not used any more: {text}"


def quote(text):
    return '"' + text.replace("\\", "\\\\").replace('"', '\\"') + '"'


def main():
    texts = used()
    tables = {path.stem: json.loads(path.read_text(encoding="utf-8"))
              for path in sorted((ROOT / "languages").glob("*.json"))}
    wrong = [line for name, table in tables.items() for line in problems(name, texts, table)]
    lines = ["// Written by tools/languages.py: do not edit.", "",
             "constexpr const char *texts[] = {", *(f"    {quote(text)}," for text in texts), "};", "",
             "struct Translation {", "  const char *code;", "  const char *texts[std::size(::texts)];", "};", "",
             "constexpr Translation translations[] = {"]
    for name, table in tables.items():
        lines += [f'    {{"{name}",', "     {", *(f"         {quote(table.get(text) or text)}," for text in texts), "     }},"]
    result = "\n".join(lines + ["};", ""])
    if "--check" not in sys.argv:
        OUT.write_text(result, encoding="utf-8", newline="\n")
    elif not OUT.is_file() or OUT.read_text(encoding="utf-8") != result:
        wrong.append("include/common/language_table.inc is old: run tools/languages.py")
    print("\n".join(wrong) or f"{len(texts)} texts in {len(tables) + 1} languages")
    return bool(wrong)


if __name__ == "__main__":
    sys.exit(main())
