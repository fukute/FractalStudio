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
