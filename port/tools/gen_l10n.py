#!/usr/bin/env python3
"""macOS 版の対訳表から C++ 版の対訳表を作る。

対訳の正本は FractalStudio/Common/LocalizationTable.swift ひとつだけにして、
移植版はそこから生成する。表を二重に持つと必ず片方が古くなる。

    python3 port/tools/gen_l10n.py

Swift の書式指定子 %@ は C の %s に直す（キー・訳文の両方）。
C++ 側のコードは %s で書くので、対応が取れていればよい。
"""
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / "FractalStudio" / "Common" / "LocalizationTable.swift"
EXTRA = Path(__file__).resolve().parent / "l10n_extra.json"
DST = ROOT / "shared" / "fsx_l10n_table.cpp"

PAIR = re.compile(r'^\s*\("((?:[^"\\]|\\.)*)",\s*"((?:[^"\\]|\\.)*)"\),\s*$', re.M)


def c_string(s: str) -> str:
    out = []
    for ch in s:
        if ch == '"':
            out.append('\\"')
        elif ch == "\\":
            out.append("\\\\")
        elif ch == "\n":
            out.append("\\n")
        else:
            out.append(ch)
    return '"' + "".join(out) + '"'


def swift_text(s: str) -> str:
    """Swift のソースに書かれた形（改行は \\n の 2 文字）を、実際の文字に戻す"""
    return re.sub(r"\\(.)", lambda m: {"n": "\n", "t": "\t"}.get(m.group(1), m.group(1)), s)


def main() -> int:
    if not SRC.exists():
        print(f"見つからない: {SRC}", file=sys.stderr)
        return 1
    text = SRC.read_text(encoding="utf-8")
    pairs = PAIR.findall(text)
    if not pairs:
        print("対訳が 1 件も取れなかった。Swift 側の書き方が変わった可能性がある", file=sys.stderr)
        return 1

    seen = {}
    for ja, en in pairs:
        ja = swift_text(ja).replace("%@", "%s")
        en = swift_text(en).replace("%@", "%s")
        if ja in seen and seen[ja] != en:
            print(f"訳が二通りある: {ja!r}", file=sys.stderr)
        seen[ja] = en
    from_swift = len(seen)

    # 移植版の画面にだけ出る文字。macOS 版に同じキーがあればそちらを使う
    added = 0
    if EXTRA.exists():
        for ja, en in json.loads(EXTRA.read_text(encoding="utf-8")).items():
            if ja.startswith("_"):
                continue
            ja = ja.replace("%@", "%s")
            en = en.replace("%@", "%s")
            if ja in seen:
                continue
            seen[ja] = en
            added += 1

    # 二分探索できるように並べる（UTF-8 のバイト順）
    items = sorted(seen.items(), key=lambda kv: kv[0].encode("utf-8"))

    lines = [
        "// 自動生成。手で直さないこと。",
        "//   もとの表: FractalStudio/Common/LocalizationTable.swift",
        "//   足した分: port/tools/l10n_extra.json",
        "//   作り直す: python3 port/tools/gen_l10n.py",
        "//",
        f"// {len(items)} 項目（macOS 版から {from_swift}、移植版で足したもの {added}）",
        "#include \"fsx_l10n.h\"",
        "",
        "namespace fsx {",
        "namespace l10n_table {",
        "",
        "const Entry kEntries[] = {",
    ]
    for ja, en in items:
        lines.append(f"    {{{c_string(ja)}, {c_string(en)}}},")
    lines += [
        "};",
        "",
        f"const int kCount = {len(items)};",
        "",
        "}  // namespace l10n_table",
        "}  // namespace fsx",
        "",
    ]
    DST.write_text("\n".join(lines), encoding="utf-8")
    print(f"{DST.relative_to(ROOT)} に {len(items)} 項目を書き出した")
    return 0


if __name__ == "__main__":
    sys.exit(main())
