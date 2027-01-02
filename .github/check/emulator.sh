# エミュレータの中で動かして、画面とログを取る（check.yml から使う）
P=io.github.fukute.fractalstudio
mkdir -p out
shot() { adb exec-out screencap -p > "out/$1.png"; v/bin/python .github/check/media.py images "${2:-360}" "out/$1.png"; }
logs() { adb logcat -d | grep -iE "SELFTEST|FATAL|E AndroidRuntime|DEBUG +:|libc +:|qt|fractal|ANR|MediaCodec|OMX|C2" | grep -viE "Compatibility|dex2oat|PackageManager|adbd" | tail -"${1:-60}"; }
alive() { if adb shell pidof $P > /dev/null; then echo "ALIVE $1"; else echo "DEAD $1"; logs 120; exit 1; fi; }
wait_for() { for _ in $(seq 1 "$2"); do adb logcat -d | grep -q "SELFTEST $1" && return 0; adb shell pidof $P > /dev/null || { alive "$1"; }; sleep 2; done; echo "::error::$1 まで進まない"; logs 120; return 1; }

adb logcat -G 8M; adb logcat -c
adb shell cmd locale set-app-locales $P --locales ja-JP
adb shell am start -W -n $P/org.qtproject.qt.android.bindings.QtActivity
sleep 5; alive start
wait_for "space result" 200; adb logcat -d | grep -o "SELFTEST.*"
wait_for "mode 1" 300; adb logcat -d | grep -o "SELFTEST.*"
for i in 0 1 2 3; do adb exec-out run-as $P cat cache/t$i.mp4 > out/t$i.mp4; done
for n in tall hevc; do adb exec-out run-as $P cat cache/$n.mp4 > out/$n.mp4; done
v/bin/python .github/check/media.py movies out/*.mp4 || echo "::error::再生できない動画がある"

sleep 14; alive relief; shot relief
adb shell input swipe 300 1300 700 1400 600; sleep 4; shot relief_turned
wait_for "mode 2" 60; sleep 10; alive space; shot space
adb shell input swipe 300 1300 700 1400 600; sleep 5; alive space_turned; shot space_turned
wait_for "mode 3" 60; sleep 12; alive buddha; shot buddha
wait_for "mode 0" 60; sleep 6; alive plane
adb shell input tap 83 261; sleep 3; shot drawer
for _ in 1 2 3 4 5 6 7; do adb shell input swipe 400 1900 400 400 250; done; sleep 3; alive movie_panel; shot movie_panel
logs 25


# ---- 保存：アプリの保存ボタン → Android の「名前を付けて保存」の画面 → できたファイル
count() { adb logcat -d | grep -c "SELFTEST $1"; }
press_save() {          # 保存画面の「保存」ボタンを探して押す
  for _ in $(seq 1 20); do
    adb shell uiautomator dump /sdcard/u.xml > /dev/null 2>&1
    XY=$(adb shell cat /sdcard/u.xml | python3 -c '
import re,sys
for n in re.findall(r"<node [^>]*>", sys.stdin.read()):
    if "android:id/button1" in n and "documentsui" in n:
        a=list(map(int,re.findall(r"\d+",re.search(r"bounds=\"([^\"]*)\"",n).group(1)))); print((a[0]+a[2])//2,(a[1]+a[3])//2); break')
    [ -n "$XY" ] && { adb shell input tap $XY; return 0; }
    sleep 2
  done
  echo "::error::保存の画面が出ない"; return 1
}
BADSAVE=0
for what in still nature movie library; do
  adb shell "run-as $P sh -c 'echo $what > cache/go'"
  sleep 5; shot "save_$what"
  press_save || { BADSAVE=1; logs 40; break; }
  if [ $what = movie ]; then sleep 4; press_save || BADSAVE=1; fi
  for _ in $(seq 1 60); do [ "$(count "save end $what")" -ge 1 ] && break; sleep 2; done
  sleep 1; alive "save_$what"; shot "saved_$what"
  [ "$(count "save end $what")" -ge 1 ] || { echo "::error::$what：保存が終わらない"; BADSAVE=1; }
done
adb logcat -d | grep -o "SELFTEST save.*"
mkdir -p out/saved; adb shell 'ls -lR /sdcard/Download /sdcard/Documents'
adb pull /sdcard/Download/. out/saved/ > /dev/null; ls -l out/saved
v/bin/python - <<'PY' || BADSAVE=1
import glob, json, sys
from PIL import Image
import av
png, mp4, js = (glob.glob("out/saved/*." + e) for e in ("png", "mp4", "json"))
for p in png:
    im = Image.open(p); im.load(); print("OK", p, im.size)
for p in mp4:
    with av.open(p) as c: print("OK", p, len(list(c.decode(video=0))), "コマ")
for p in js: json.load(open(p, encoding="utf-8")); print("OK", p)
if (len(png), len(mp4), len(js)) != (2, 2, 1): sys.exit(f"::error::保存したファイルの数が違う: {png} {mp4} {js}")
PY

# ---- お気に入りの共有：共有ファイルを作り、起動し直したあとも同じファイルに書けるか
adb shell "run-as $P sh -c 'echo share > cache/go'"
sleep 6; press_save || BADSAVE=1
for _ in $(seq 1 30); do [ "$(count "share on")" -ge 1 ] && break; sleep 1; done
sleep 2; shot share
for _ in $(seq 1 30); do [ "$(count "save end share")" -ge 1 ] && break; sleep 1; done
sleep 1; shot share_library
adb shell am force-stop $P; sleep 2
adb shell am start -W -n $P/org.qtproject.qt.android.bindings.QtActivity
for _ in $(seq 1 40); do [ "$(count "share again")" -ge 1 ] && break; sleep 1; done
adb logcat -d | grep -o "SELFTEST share.*"
adb pull "/sdcard/Download/FractalStudio Favorites.json" out/share.json || adb pull "/sdcard/Documents/FractalStudio Favorites.json" out/share.json
python3 -c '
import json
n = sorted(i["name"] + ("（絵あり）" if i.get("thumb") else "") for i in json.load(open("out/share.json", encoding="utf-8"))["items"]); print(n)
assert n == ["Android から（絵あり）", "起動し直したあと"]' || { echo "::error::共有ファイルの中身が違う"; logs 40; BADSAVE=1; }
exit $BADSAVE
