#!/usr/bin/env python3
"""Swift の構文をざっと確かめる。

Xcode の無い環境で書き換えたあとに、括弧の閉じ忘れのような壊れ方をしていないかを
見るためのもの。型の検査はできないので、これが通っても必ずビルドできるとは限らない。

    pip install tree_sitter tree_sitter_swift
    python3 port/tools/swcheck.py FractalStudio/*/*.swift
"""
import sys

try:
    from tree_sitter import Language, Parser
    import tree_sitter_swift
except ImportError:
    print("tree_sitter と tree_sitter_swift が要ります: "
          "pip install tree_sitter tree_sitter_swift", file=sys.stderr)
    sys.exit(2)

LANG = Language(tree_sitter_swift.language())


def walk_errors(node, out, limit=12):
    """ERROR と MISSING の節点を集める"""
    if len(out) >= limit:
        return
    if node.type == "ERROR" or node.is_missing:
        out.append(node)
        return          # 中は見ない（同じ場所で何件も出るため）
    for c in node.children:
        walk_errors(c, out, limit)


def check(path):
    src = open(path, "rb").read()
    tree = Parser(LANG).parse(src)
    errs = []
    walk_errors(tree.root_node, errs)
    if not errs:
        print(f"ok  {path}")
        return True
    print(f"NG  {path}")
    lines = src.split(b"\n")
    for n in errs:
        row = n.start_point[0]
        text = lines[row].decode("utf-8", "replace").strip() if row < len(lines) else ""
        kind = "足りない" if n.is_missing else "構文エラー"
        print(f"    {row + 1} 行目 [{kind}] {text[:100]}")
    return False


def main(argv):
    if len(argv) < 2:
        print(__doc__)
        return 2
    ok = True
    for p in argv[1:]:
        ok &= check(p)
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
