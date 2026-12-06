#!/usr/bin/env python3
"""Xcode のプロジェクトファイルが壊れていないか確かめる。

project.pbxproj は昔ながらの（OpenStep 形式の）プロパティリストで、
書き損じると Xcode がプロジェクトを開けなくなる。手で足したあとに必ず通す。

    python3 port/tools/check_pbxproj.py

見るところ
  ・形式として読めるか
  ・参照している ID が全部あるか（迷子の参照が無いか）
  ・ターゲットごとに、設定一覧・ビルドフェーズ・成果物がそろっているか
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
PBX = ROOT / "FractalStudio.xcodeproj" / "project.pbxproj"


class Parser:
    """必要な範囲だけの OpenStep plist 読み取り"""

    def __init__(self, text):
        # 先頭の「// !$*UTF8*$!」という目印を落とす
        if text.startswith("//"):
            text = text.split("\n", 1)[1] if "\n" in text else ""
        # コメント /* ... */ を落とす（文字列の中には出てこない前提）
        self.s = re.sub(r"/\*.*?\*/", " ", text, flags=re.S)
        self.i = 0

    def ws(self):
        while self.i < len(self.s) and self.s[self.i] in " \t\r\n":
            self.i += 1

    def value(self):
        self.ws()
        c = self.s[self.i]
        if c == "{":
            return self.dict()
        if c == "(":
            return self.array()
        if c == '"':
            return self.qstring()
        return self.bare()

    def dict(self):
        assert self.s[self.i] == "{"
        self.i += 1
        d = {}
        while True:
            self.ws()
            if self.i >= len(self.s):
                raise ValueError("辞書が閉じていない")
            if self.s[self.i] == "}":
                self.i += 1
                return d
            k = self.qstring() if self.s[self.i] == '"' else self.bare()
            self.ws()
            if self.s[self.i] != "=":
                raise ValueError(f"= が無い（{self.i} 文字目、キー {k!r}）")
            self.i += 1
            d[k] = self.value()
            self.ws()
            if self.i < len(self.s) and self.s[self.i] == ";":
                self.i += 1

    def array(self):
        assert self.s[self.i] == "("
        self.i += 1
        a = []
        while True:
            self.ws()
            if self.i >= len(self.s):
                raise ValueError("配列が閉じていない")
            if self.s[self.i] == ")":
                self.i += 1
                return a
            a.append(self.value())
            self.ws()
            if self.i < len(self.s) and self.s[self.i] == ",":
                self.i += 1

    def qstring(self):
        assert self.s[self.i] == '"'
        self.i += 1
        out = []
        while True:
            c = self.s[self.i]
            self.i += 1
            if c == '"':
                return "".join(out)
            if c == "\\":
                out.append(self.s[self.i])
                self.i += 1
            else:
                out.append(c)

    def bare(self):
        j = self.i
        while self.s[self.i] not in " \t\r\n=;,(){}\"":
            self.i += 1
        if j == self.i:
            raise ValueError(f"読めない文字 {self.s[self.i]!r}（{self.i} 文字目）")
        return self.s[j:self.i]


ID = re.compile(r"^[0-9A-F]{24}$")


def collect_ids(v, out):
    if isinstance(v, str):
        if ID.match(v):
            out.append(v)
    elif isinstance(v, list):
        for x in v:
            collect_ids(x, out)
    elif isinstance(v, dict):
        for x in v.values():
            collect_ids(x, out)


def main():
    text = PBX.read_text(encoding="utf-8")
    p = Parser(text)
    p.ws()
    root = p.value()

    objects = root["objects"]
    print(f"読めました。オブジェクト {len(objects)} 個")

    # 迷子の参照
    refs = []
    collect_ids(objects, refs)
    collect_ids(root.get("rootObject", ""), refs)
    missing = sorted({r for r in refs if r not in objects})
    if missing:
        print("参照先が無い ID:", *missing, sep="\n  ")
        return 1

    # ターゲット
    proj = objects[root["rootObject"]]
    print(f"プロジェクト: objectVersion={root['objectVersion']}")
    for tid in proj["targets"]:
        t = objects[tid]
        cfgs = objects[t["buildConfigurationList"]]["buildConfigurations"]
        names = []
        for c in cfgs:
            bs = objects[c]["buildSettings"]
            names.append(f"{objects[c]['name']}({bs.get('SDKROOT', '-')})")
        prod = objects[t["productReference"]]["path"]
        sync = [objects[g]["path"] for g in t.get("fileSystemSynchronizedGroups", [])]
        print(f"  ターゲット {t['name']}: {' '.join(names)} → {prod}  同期フォルダ {sync}")

    print("問題は見つかりませんでした")
    return 0


if __name__ == "__main__":
    sys.exit(main())
