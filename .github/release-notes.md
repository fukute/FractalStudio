AI（Claude）と作っている、開発途中の版です。不具合があるかもしれません。
This is a work-in-progress build, developed with AI (Claude). Expect bugs.

数式フラクタル（平面・高低差 3D・立体 3D・ブッダブロ）、自然物 149 種、拡大先の自動生成、動画の書き出し。
Formula fractals (2D, relief 3D, solid 3D, Buddhabrot), 149 natural objects, auto-zoom and video export.

| OS | ファイル / File |
|---|---|
| macOS 14 以降（Apple シリコン・Intel） | `FractalStudio-@VERSION@-macos-universal.zip` |
| Windows 10 / 11（64 ビット） | `FractalStudio-@VERSION@-windows-x64.zip` |
| Linux（x64、Ubuntu 22.04 以降など） | `FractalStudio-@VERSION@-linux-x64.tar.gz` |
@ANDROID@| Android 9 以降（arm64） | `FractalStudio-@VERSION@-android-arm64.apk` |

### beta1 から変わったこと

- **高低差 3D**：ゆるやかで明るい見え方を初期値にしました。近づくと見えている所を細かく計算し直し、
  地形を画面いっぱいまで描きます。奥の細い突起が高くそびえて見える問題も直しました。
- 絵の右下のアイコンから、カメラの距離と視野角をいつでも変えられます（高低差・立体）。
- 大きい画像の書き出しに、進み具合と中断を付けました。使うメモリも減らしました。
- カメラをいちばん近づけたあと、何も描かれなくなる問題を直しました。

### What's new since beta1

- **Relief 3D**: gentler, brighter defaults; the visible area is recomputed in finer detail as you get closer, and the
  terrain now fills the whole view. Thin spikes no longer look taller in the distance.
- Camera distance and field of view sliders are always available from the icon at the bottom right (relief and solid 3D).
- Large image exports show progress, can be cancelled, and use less memory.
- Fixed nothing being drawn after moving the camera as close as possible.

### 初めて開くとき

- **macOS**：Apple の審査（公証）を受けていないので、開くと止められます。いちど開いたあと、
  「システム設定」→「プライバシーとセキュリティ」のいちばん下で「このまま開く」を押してください。
- **Windows**：全部展開してから `bin` の `FractalStudio.exe` を開きます。青い画面が出たら
  「詳細情報」→「実行」を押してください。
- **Linux**：展開して `bin/FractalStudio` を実行します。動画を MP4 で書き出すには `ffmpeg` を入れてください
  （無いときは MOV になります）。
@ANDROID@- **Android**：ファイルを開き、「提供元不明のアプリ」を許可すると入ります。
@ANDROID@  試験版のため、次の版は上書きで入れられないことがあります。そのときは一度消してから入れてください
@ANDROID@  （アプリの中のライブラリも消えます）。

iPhone / iPad 版は、ソースから Xcode でビルドしてください。

### First launch

- **macOS**: the app is not notarised. Open it once, then go to System Settings → Privacy & Security and choose “Open Anyway”.
- **Windows**: extract everything, run `bin\FractalStudio.exe`; if SmartScreen appears choose “More info” → “Run anyway”.
- **Linux**: extract and run `bin/FractalStudio`. Install `ffmpeg` to export MP4 (without it, videos are saved as MOV).
@ANDROID@- **Android**: open the APK and allow installing from this source. This is a test build: a later version
@ANDROID@  may require uninstalling this one first, which also deletes the library saved in the app.

For iPhone / iPad, build from source with Xcode.

---

本体は MIT License。Windows・Linux 版は Qt 6 を LGPLv3 で使っています（`licenses` フォルダ）。
MIT License. The Windows and Linux builds use Qt 6 under the LGPLv3 (see the `licenses` folder).
