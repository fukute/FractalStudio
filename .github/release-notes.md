AI（Claude）と作っている、開発途中の版です。不具合があるかもしれません。
This is a work-in-progress build, developed with AI (Claude). Expect bugs.

| OS | ファイル / File |
|---|---|
| macOS 14 以降（Apple シリコン・Intel） | `FractalStudio-@VERSION@-macos-universal.zip` |
| Windows 10 / 11（64 ビット） | `FractalStudio-@VERSION@-windows-x64.zip` |
| Linux（x64、Ubuntu 22.04 以降など） | `FractalStudio-@VERSION@-linux-x64.tar.gz` |
| Android 9 以降（arm64） | `FractalStudio-@VERSION@-android-arm64.apk` |

### 初めて開くとき

- **macOS**：Apple の審査（公証）を受けていないので、開くと止められます。いちど開いたあと、
  「システム設定」→「プライバシーとセキュリティ」のいちばん下で「このまま開く」を押してください。
- **Windows**：全部展開してから `bin` の `FractalStudio.exe` を開きます。青い画面が出たら
  「詳細情報」→「実行」を押してください。
- **Linux**：展開して `bin/FractalStudio` を実行します。
- **Android**：ファイルを開き、「提供元不明のアプリ」を許可すると入ります。

iPhone / iPad 版は、ソースから Xcode でビルドしてください。

### First launch

- **macOS**: the app is not notarised. Open it once, then go to System Settings → Privacy & Security and choose “Open Anyway”.
- **Windows**: extract everything, run `bin\FractalStudio.exe`; if SmartScreen appears choose “More info” → “Run anyway”.
- **Linux**: extract and run `bin/FractalStudio`.
- **Android**: open the APK and allow installing from this source.

For iPhone / iPad, build from source with Xcode.

---

本体は MIT License。Windows・Linux・Android 版は Qt 6 を LGPLv3 で使っています（`licenses` フォルダ）。
MIT License. The Windows, Linux and Android builds use Qt 6 under the LGPLv3 (see the `licenses` folder).
