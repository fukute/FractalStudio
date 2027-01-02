# Mac・iPhone・iPad 版が書き戻した共有ファイルに、両方の 1 件ずつが絵と一緒に入っているか
import json, sys
j = json.load(open(sys.argv[1], encoding="utf-8"))
got = {i["name"]: len(i.get("thumb", "")) for i in j["items"]}
print(got)
if set(got) != {"Windows から", "Mac から"} or min(got.values()) < 1000:
    sys.exit("::error::共有ファイルの中身が違う")
