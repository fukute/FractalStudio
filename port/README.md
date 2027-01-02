# 移植版（Windows / Linux / Android）

macOS 版と**同じ計算核**を使い、画面だけを Qt で作り直したものです。
数式フラクタル（平面・高低差 3D・立体 3D・ブッダブロ）、拡大先の自動生成、動画の書き出し、
自然物フラクタル 149 種が動きます。

| | |
|---|---|
| 画面 | Qt 6 Widgets（Qt 5.15 でもビルドできます） |
| 言語 | C++17 ／ 計算核は C を C++ としてビルド |
| ビルド | Visual Studio 2022 / 2026 のソリューション、CMake、Android Studio のプロジェクト |
| 対応 | Windows 10/11 (x64)、Linux (X11 / Wayland)、Android 9 以上 (arm64。Qt 6.8 以上が必要) |

---

## 構成

```
FractalStudio/Core/   計算核（C）。macOS 版とまったく同じファイル
shared/               画面に依存しない共通部分（C++）
port/qt/              Qt の画面
port/vs/              Visual Studio のソリューション
port/android-studio/  Android Studio で開くプロジェクト
port/android/         Android のアイコンと、Qt Creator でビルドするときの設定
port/CMakeLists.txt   CMake（Linux と、VS の「フォルダーを開く」用）
port/fc_port.h        MSVC 向けの互換ヘッダ
port/tools/           対訳表を作り直すスクリプト
port/tests/           計算の一致を確かめるプログラム
```

`shared/` は macOS 版の Swift を C++ に写したものです。対応は次のとおり。

| shared/ | macOS 版 |
|---|---|
| `fsx_color.*` | `Common/ColorTypes.swift`, `Common/Gradient.swift` |
| `fsx_types.*`, `fsx_modes.*` | `Fractal/FractalTypes.swift` |
| `fsx_render.*` | `Fractal/FormulaEngine.swift` |
| `fsx_relief.*` | `Fractal/ReliefRenderer.swift` |
| `fsx_buddha.*` | `Fractal/BuddhaEngine.swift` |
| `fsx_space.*`, `space3d.glsl` | `Fractal/Renderer3D.swift`, `Fractal/Shaders.metal` |
| `fsx_zoom.*` | `Fractal/AutoZoom.swift`, `Fractal/NucleusSearch.swift` |
| `fsx_scene.*` | `Fractal/FractalModel.swift` の書き出しの部分 |
| `fsx_nature.*` | `Nature/NatureCatalog.swift`, `Nature/NatureModel.swift` |
| `fsx_library.*` | `Library/LibraryStore.swift` |
| `fsx_l10n.*` | `Common/Localization.swift` |
| `fsx_json.*` | （Swift の `Codable` にあたるもの） |

---

## Windows でのビルド

### 1. 必要なものを入れる

- **Visual Studio 2022 か 2026**（ワークロード「C++ によるデスクトップ開発」）
- **Qt 6**（[Qt Online Installer](https://www.qt.io/download-qt-installer)）
  - 選ぶもの: `Qt 6.12.x` → `MSVC 2022 64-bit`（6.8 以上。Visual Studio 2026 でも「MSVC 2022」を選びます）
  - 個人利用・オープンソースなら **LGPLv3** で無償です

### 2. Qt の場所を教える

環境変数 `QTDIR` に Qt を入れた場所を設定します。

```
QTDIR = C:\Qt\6.12.1\msvc2022_64
```

設定したら Visual Studio を開き直してください。
設定しない場合は `port\vs\Qt.props` の既定値（`C:\Qt\6.12.1\msvc2022_64`）が使われます。

### 3. 開いてビルド

`port\vs\FractalStudio.sln` を Visual Studio で開き、**Release / x64** でビルドします。
`port\vs\build\Release\FractalStudio.exe` ができます。

Qt の DLL はビルドのあとに `windeployqt` が自動で隣に並べます。
そのフォルダをまるごとコピーすれば、Qt の入っていない PC でも動きます。

> **Qt VS Tools（拡張機能）は要りません。** moc と rcc はプロジェクトが直接呼びます。

### CMake で建てる場合

Visual Studio の「フォルダーを開く」で `port` フォルダを開くと、`CMakePresets.json`
が読まれて `windows-msvc` の構成が出ます。コマンドラインからは次のとおりです。

```bat
cmake -S port -B build -G "Visual Studio 17 2022" -A x64 -DCMAKE_PREFIX_PATH=%QTDIR%
cmake --build build --config Release
```

---

## Linux でのビルド

```sh
# Debian / Ubuntu
sudo apt install build-essential cmake qt6-base-dev

cmake -S port -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
./build/FractalStudio
```

Fedora なら `sudo dnf install gcc-c++ cmake qt6-qtbase-devel`、
Arch なら `sudo pacman -S base-devel cmake qt6-base` です。

---

## Android

`port/android-studio` を **Android Studio で開いて ▶ を押す**と、C++ のビルドから
電話への転送まで進みます。画面は Windows / Linux 版と同じ `port/qt` のコードで、
指で使う部分だけが `port/qt/TouchUI.*` と `ImageView.*` に分けてあります。

対象は Android 9 以上の arm64 の端末です（動作の目標は Google Pixel 4 / Android 13）。

### 1. 用意するもの（Mac）

| 入れるもの | 選ぶところ |
|---|---|
| **Qt 6.12** | [Qt のインストーラ](https://www.qt.io/download-qt-installer-oss)で「カスタム」を選び、Qt 6.12.x の下の **macOS** と **Android** の両方に印を付ける。その下の Tools にある CMake と Ninja も入れる |
| **Android Studio** | [最新版](https://developer.android.com/studio)。古い版では、Qt 6.12 が使う Android Gradle Plugin 9.2 を読めないことがある |
| **SDK Platform 37** | Android Studio の Settings → Languages & Frameworks → Android SDK → **SDK Platforms** |
| **Build-Tools 37** と **NDK 30** | 同じ画面の **SDK Tools**。右下の **Show Package Details** に印を付けると版を選べる。NDK は `30.0.16248370` |

Qt は 6.8 以上なら動くように作ってありますが、確かめているのは 6.12 です。
NDK は Qt の版によって勧められているものが違います（6.8 は 26、6.9〜6.11 は 27、6.12 は 30）。

### 2. 開いて動かす

1. Android Studio で **Open** → `FractalStudio/port/android-studio` を選ぶ
   （リポジトリのいちばん上ではなく、このフォルダ）
2. 初めは必要なものを取り込むので数分かかる。下の Build の欄に
   `Fractal Studio / Qt 6.12.x / NDK 30…` と、見つけた場所が出れば準備完了
3. Pixel 4 の「設定」→「デバイス情報」→「ビルド番号」を 7 回押し、
   「システム」→「開発者向けオプション」→ **USB デバッグ** を入れる
4. USB でつなぎ、電話に出る「USB デバッグを許可しますか」を許可する
5. 上の機種の欄で Pixel 4 を選び、**▶** を押す

1 回目は C++ を全部ビルドするので数分かかります。2 回目からは変わったところだけです。
▶（debug）のときも C++ は最適化してビルドするので、速さは公開用と変わりません。

APK のファイルが要るときは Build → Generate App Bundles or APKs → Generate APKs です。

### うまくいかないとき

| 表示 | すること |
|---|---|
| 【Fractal Studio】…が見つかりません | 書いてあるものを入れて、File → Sync Project with Gradle Files。別の場所に入れてあるときは `port/android-studio/local.properties` に `qt.dir=` などを書く（書き方は `settings.gradle` の先頭） |
| 【Fractal Studio】…で止まりました | Build の欄をさかのぼり、最初の `error` の行を見る |
| incompatible version (AGP 9.2…) | Android Studio を最新版にする |
| Gradle JDK の版が合わない | Settings → Build, Execution, Deployment → Build Tools → Gradle の Gradle JDK を、付属の **jbr-21** 以上にする |

### 指の操作

| | |
|---|---|
| 1 本でなぞる | 平面・ブッダブロは移動、高低差・立体は向きを変える |
| 2 本でなぞる | 移動 |
| つまむ | 拡大・縮小（指の間の点が中心） |
| 2 回たたく | その点を中心に 2 倍（立体では何もしない） |
| 2 本指でたたく | 1/2 に戻す（平面・ブッダブロ） |
| 長押し | 平面・ブッダブロはその点のジュリア集合、高低差・立体はその点を回転の中心に |
| 左上の ☰ ／右上の ▼ | 設定の引き出し ／ 情報の表示 |
| タブの右端の ⋮ | 保存、お気に入りに追加、表示を戻す、言語 |
| 「戻る」 | 引き出しを閉じる → 最初の画面 → 2 回で終了 |

Linux でも `FSX_TOUCH=1 ./FractalStudio` で同じ画面になります。
指の動きを送って確かめる試験は `port/tests/touch.cpp` です。

### Android ならではの注意

| | |
|---|---|
| 速さ | 摂動法の深い拡大は、スマートフォンでは数十秒かかることがあります。「なめらかさ」を 1×1 に落とすと速くなります |
| 保存先 | ライブラリはアプリ専用の場所に入ります。PNG の書き出しは「名前を付けて保存」から選んだ場所に出ます |
| メモリ | 書き出しの大きさを上げすぎるとアプリが落ちます。端末では 4000×3000 くらいまでを目安に |
| 動画 | 書き出している間は画面が消えないようにしてあります。ほかのアプリに切り替えると、OS に止められることがあります |

### Android Studio を使わないとき

Qt Creator で `port/CMakeLists.txt` を開き、キットに Android (arm64-v8a) を選びます。
コマンドラインなら次のとおりです（`port/android` の設定とアイコンが使われます）。

```sh
~/Qt/6.12.1/android_arm64_v8a/bin/qt-cmake -S port -B build-android \
    -DCMAKE_BUILD_TYPE=Release \
    -DANDROID_SDK_ROOT=$HOME/Library/Android/sdk \
    -DANDROID_NDK_ROOT=$HOME/Library/Android/sdk/ndk/30.0.16248370
cmake --build build-android --target apk -j
```

> **確かめたこと**
> GitHub Actions で APK を作り、Android 13 のエミュレータ（Pixel 4 の画面、x86_64 版）で、
> 起動・移動・長押し・設定・自然物・保存の画面・横向きまで動くことを確かめました。
> 平面 2D と自然物は、Google Pixel 4（Android 13）の実機でも動くことを確かめてあります。
> あとから足した高低差・立体・ブッダブロ・動画は、エミュレータでの確認までです
> （立体は OpenGL ES 3.0、動画は端末の H.264 / H.265 の変換器を使います）。

`port/android-studio` の `gradlew` と `gradle-wrapper.jar` は Gradle のもので、Apache License 2.0 です。

---

## 実行ファイルを公開する（GitHub Releases）

`.github/workflows/release.yml` が、GitHub のビルド用マシンで macOS・Windows・Linux・Android の
4 種類を作り、**Releases に下書き**として置きます。手元に各 OS のパソコンは要りません。

Android 版を入れたくないときは、Run workflow の「Android 版も下書きに入れる」の印を外します。

1. GitHub の **Actions** → 「実行ファイルを作る」 → **Run workflow** で版の名前（`v1.0-beta2` など）を入れる。
   `v` で始まるタグを push しても同じ
2. 10 分前後で **Releases** に下書きができる（自分にだけ見える）
3. ファイルを落として動くことを確かめ、説明を直して **Publish release** を押す

同じ名前の下書きがあれば差し替え、もう公開した版は上書きしません。

| 版 | 中身 | 受け取った人がすること |
|---|---|---|
| macOS | `.app`（Apple シリコン・Intel 両対応） | 公証を受けていないので、初回だけ「システム設定 → プライバシーとセキュリティ → このまま開く」 |
| Windows | Qt の DLL ごと入った zip | 展開して `bin\FractalStudio.exe`。初回だけ「詳細情報 → 実行」 |
| Linux | Qt ごと入った tar.gz（Ubuntu 22.04 以降など） | 展開して `bin/FractalStudio` |
| Android | APK（arm64） | 「提供元不明のアプリ」を許可 |
| iPhone / iPad | なし | ファイルでは配れない仕組み。App Store か TestFlight を使う |

macOS の警告をなくすには、Apple Developer Program（有料）に入って署名と公証を受けます。

### 動作を確かめる

`.github/workflows/check.yml`（Actions の「動作を確かめる」）は、公開するものは作らず、Windows と
Android 13 のエミュレータで、画面・立体の描画・動画の書き出しを実際に動かします。
撮った画面と動画は、結果のページの Artifacts に入ります。

### Android の署名の鍵（公開する前に 1 回だけ）

鍵を登録しないと、毎回ちがう開発用の鍵で署名されます。すると新しい版を**上書きで入れられず**、
いったん消すことになり、アプリの中のライブラリも消えます。公開する前に自分の鍵を作ってください。

```sh
keytool -genkeypair -v -keystore fractalstudio.keystore -alias fractalstudio \
        -keyalg RSA -keysize 4096 -validity 10000
base64 -i fractalstudio.keystore | pbcopy      # Mac：中身を文字にしてコピー
```

`keytool` が無いときは、Android Studio に付いているものを使えます
（`/Applications/Android Studio.app/Contents/jbr/Contents/Home/bin/keytool`）。

GitHub のリポジトリの Settings → Secrets and variables → Actions → **New repository secret** で登録します。

| 名前 | 中身 |
|---|---|
| `ANDROID_KEYSTORE_BASE64` | 上でコピーした文字 |
| `ANDROID_KEYSTORE_PASSWORD` | 鍵を作ったときに決めた合言葉 |
| `ANDROID_KEY_ALIAS` | `fractalstudio` |

鍵のファイルと合言葉は、なくすと同じアプリとして更新できなくなります。安全な所に控えを取り、
**リポジトリには絶対に入れないでください**。

### ライセンス

Qt は LGPLv3 で使っています。まとめたファイルには `port/licenses` の中身（ライセンスと入手先）を入れています。
Qt は別のファイルのまま入れ、手を加えていません。

---

## 計算核を Windows へ持っていくときの勘どころ

計算核は C99 で書かれていて、Apple の clang 向けです。MSVC との差は 4 つだけでした。
複素数だけは計算核の側の表記を `Core/fc_cplx.h` の名前に直し（計算の手順は同じ）、
残りは `port/fc_port.h` を `/FI`（強制インクルード）で頭に差し込んで埋めています。

| 差 | 対応 |
|---|---|
| **複素数** | MSVC の C コンパイラは C99 の `_Complex` 演算に対応していない。計算核を **C++ としてビルド**し、`Core/fc_cplx.h` が `std::complex<double>` に写す |
| **原子操作** | `__atomic_fetch_add` などを `_Interlocked*` に写す |
| **スレッド** | `pthread_create` / `pthread_join` を Win32 に写す。`<pthread.h>` と `<unistd.h>` は空のものを `port/msvc_stubs/` に置く |
| **小物** | `__thread` → `__declspec(thread)`、`__builtin_ctz` → `_BitScanForward`、`sysconf` → `GetSystemInfo` |

### 計算が変わっていないことの確認

同じソースを C と C++ の両方でビルドし、出てきた数値のハッシュを比べます。

```sh
cmake -S port -B build -DFSX_BUILD_TESTS=ON && cmake --build build -j
./build/fsx_parity
```

数式 8 種（倍精度・4 倍精度・摂動法）と自然物 15 エンジン、レイトレーサについて、
**C ビルドと C++ ビルドの結果はビット単位で一致**します。

浮動小数点の最適化でこの一致が崩れるので、`/fp:precise`（MSVC）と
`-ffp-contract=off`（GCC / Clang）を必ず指定しています。`/fp:fast` は使えません。

### 処理系が変わると絵が変わる 2 つのエンジン

自然物の **`lsystem`（L システムの植物）と `branching`（枝分かれ）** だけは、
GCC と Clang で違う絵になります（同じ処理系なら何度やっても同じ絵です）。

原因は最適化ではなく、**数学関数の最終桁**です。`sinf` などの結果が処理系の
ライブラリ間で 1 ulp 違うことがあり、この 2 つは「枝を伸ばすか止めるか」を
その値の比較で決めているため、末尾の 1 桁の差がそこから先の枝ぶり全体を変えます。

つまり「別の個体が生える」のであって、おかしな絵になるわけではありません。
同じ理由で macOS 版と Windows 版でもこの 2 つは別の個体になります。
形をそろえたい場合は、乱数シードではなくこの性質が効いているので、
同じ絵を得るには同じ処理系でビルドする必要があります。
ほかの 13 エンジンと数式フラクタルは処理系をまたいでも一致します。

---

## 多言語

対訳表の正本は macOS 版の `FractalStudio/Common/LocalizationTable.swift` です。
移植版の表はそこから生成します。表を二重に持つと必ず片方が古くなるためです。

```sh
python3 port/tools/gen_l10n.py
```

移植版の画面にしか出ない文字は `port/tools/l10n_extra.json` に足します。
生成されるのは `shared/fsx_l10n_table.cpp`（約 990 項目）です。

---

## 保存データ

お気に入りライブラリの保存形式は macOS 版とそろえてあります。クラウドのフォルダに置いた 1 つの共有ファイルで、
ほかの端末と同じ一覧にすることもできます（[使い方](../README.md#ほかの端末と同じ一覧にするクラウドで共有)）。

| | 置き場所 |
|---|---|
| Windows | `%APPDATA%\FractalStudio\Library` |
| Linux | `~/.local/share/FractalStudio/Library` |
| macOS | `~/Library/Application Support/FractalStudio/Library` |

`index.json` は Mac で作ったものをそのまま読めますし、その逆もできます。
立体・ブッダブロ・動画の設定やキーフレームも入ります。

---

## いまできること・まだできないこと

| | 状態 |
|---|---|
| 数式フラクタル（平面 2D） | ○ |
| 着色方式 19 種・配色・仕上げ | ○ |
| 倍精度 / 4 倍精度 / 摂動法の自動切替 | ○ |
| 自然物フラクタル 149 種 | ○ |
| ライブラリ（保存・呼び戻し・書き出し・クラウドで共有） | ○ |
| 日本語 / English の切り替え | ○ |
| PNG 書き出し（高解像度） | ○ |
| 高低差 3D | ○ |
| 立体 3D（マンデルバルブ等 5 種） | ○（GPU。使えないときは CPU） |
| ブッダブロ | ○ |
| 核探し・拡大先の自動生成 | ○（同じ乱数の種なら macOS 版と同じ場所になります） |
| 動画の書き出し | ○ |
| 平面 2D の GPU 計算（macOS 版は Metal） | まだ。CPU で計算します |
| 配色の編集・有名なジュリア集合の一覧・画面上のズームバー | まだ（macOS 版だけ） |

### 立体の GPU

OpenGL 3.3（Android は OpenGL ES 3.0）で描きます。描き方は `shared/space3d.glsl` の 1 つだけで、
同じファイルを CPU 版（`shared/fsx_space.cpp`）も取り込んで使うので、どちらで描いても同じ絵になります。
初めて使うときに小さな絵を GPU と CPU の両方で描いて比べ、違っていたら GPU は使いません。
GPU が使えないとき・失敗したときは自動で CPU に切り替わり、設定の「カメラ」の下に理由が出ます。

### 動画の変換器

| | 使うもの | 形式 |
|---|---|---|
| Windows | Media Foundation（OS に付いているもの） | MP4（H.264 / H.265） |
| Android | MediaCodec（端末に付いているもの） | MP4（H.264 / H.265） |
| Linux | `ffmpeg` コマンド。`sudo apt install ffmpeg` など | MP4（H.264 / H.265） |
| Linux で ffmpeg が無いとき | 自前の書き出し | MOV（Motion JPEG。ファイルは大きい） |

H.265 の変換器が無いときは H.264 で書きます。Windows の「N」版は、設定の「オプション機能」で
メディア機能パックを入れると使えます。

## 操作

マウスは macOS 版と同じです（⌘ は Ctrl、⌥ は Alt）。

| | |
|---|---|
| ☰（絵の左上） | 設定パネルの出し入れ |
| いちばん上の一覧 | 表示方式（平面 2D / 高低差 3D / 立体 3D / ブッダブロ） |
| ドラッグ | 平面・ブッダブロ・高低差は、囲んだ範囲を拡大。立体は向きを変える |
| Shift + ドラッグ | 高低差は向きを変える。立体は囲んだ範囲に近づく |
| 右ドラッグ | 平行に動かす（平面・ブッダブロは Ctrl + ドラッグでも） |
| Esc | ドラッグの途中で取り消す |
| ホイール・つまむ | 拡大・縮小（マウスの位置を中心に。立体は前後に動く） |
| ダブルクリック | その点を 2 倍に（立体を除く） |
| 右クリック | 縮小（平面・ブッダブロは Shift + クリックでも） |
| Alt + クリック | 平面はその点をジュリア集合の c に、高低差・立体はその点を回転の中心に |
| Ctrl + Z | 一つ前の表示に戻る |
| Ctrl + S | PNG で保存 |
| Ctrl + D | お気に入りに追加（絵の右上の ☆ と同じ） |
| Ctrl + 0 | 表示を戻す |

### 情報の出し方

絵の右上の ▼ で、状態・中心座標・計算方式を出し入れします。
窓が広いときは最初から出ていて、狭いときは隠れています。切り替えた状態は次回も使います。
座標を全桁でほしいときは、メニューの「表示 → 中心座標をコピー」を使ってください。

### 設定パネルの出し方

窓が広いときは左に並べて置き、狭いときは絵を全面に使って**左から引き出す**形になります。
切り替わる幅は、どちらのタブも 820px です。
どちらの場合も、出し入れは絵の左上の ☰ 1 つで行います。
引き出しているときは、絵の見えている部分を触っても閉じられます。

macOS・iOS 版も同じ作りです（`FractalStudio/Common/PanelLayout.swift`）。
