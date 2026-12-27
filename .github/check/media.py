"""できた動画と画面を調べる（check.yml から使う）

    media.py movies  a.mp4 b.mov …     実際に再生できるか。コマ数・大きさ・形式と、1 コマ目の平均の色。最初と最後のコマもログに出す
    media.py images 700 a.png b.png …  幅 700 に縮めて、ログに「IMG 名前 （文字にした JPEG）」と出す
"""
import base64
import io
import os
import sys

from PIL import Image, ImageStat


def show(name, im, width):
    im = im.convert("RGB")
    im = im.resize((width, im.height * width // im.width), Image.LANCZOS)
    b = io.BytesIO()
    im.save(b, "JPEG", quality=60)
    print("IMG", name, base64.b64encode(b.getvalue()).decode())


def movies(paths):
    import av
    bad = 0
    for p in paths:
        try:
            with av.open(p) as c:
                s = c.streams.video[0]
                frames = [f for f in c.decode(video=0)]
                first, last = frames[0].to_image(), frames[-1].to_image()
                mean = tuple(round(v, 1) for v in ImageStat.Stat(first).mean)
                print(f"{p}: {s.codec_context.name} {s.codec_context.width}x{s.codec_context.height} {float(s.average_rate):g} fps {len(frames)} コマ 平均の色 {mean}")
                pair = Image.new("RGB", (first.width * 2, first.height))
                pair.paste(first, (0, 0))
                pair.paste(last, (first.width, 0))
                show(os.path.basename(p).split(".")[0], pair, 420)
        except Exception as e:                      # 開けないファイルは、理由を出して続ける
            print(f"::error::{p} を再生できない: {e}")
            bad = 1
    sys.exit(bad)


if sys.argv[1] == "movies":
    movies(sys.argv[2:])
else:
    for p in sys.argv[3:]:
        show(os.path.basename(p).split(".")[0], Image.open(p), int(sys.argv[2]))
