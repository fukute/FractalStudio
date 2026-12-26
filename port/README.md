# 移植版（Windows / Linux）

macOS 版と**同じ計算核**を使い、画面だけを Qt で作り直したものです。
数式フラクタルの 2D 表示と、自然物フラクタル 149 種が動きます。

| | |
|---|---|
| 画面 | Qt 6 Widgets（Qt 5.15 でもビルドできます） |
| 言語 | C++17 ／ 計算核は C を C++ としてビルド |
| ビルド | Visual Studio 2022 のソリューション、または CMake |
| 対応 | Windows 10/11 (x64)、Linux (X11 / Wayland) |

---

## 構成

```
FractalStudio/Core/   計算核（C）。macOS 版とまったく同じファイル
shared/               画面に依存しない共通部分（C++）
port/qt/              Qt の画面
port/vs/              Visual Studio のソリューション
port/CMakeLists.txt   CMake（Linux と、VS の「フォルダーを開く」用）
port/fc_port.h        MSVC 向けの互換ヘッダ
port/tools/           対訳表を作り直すスクリプト
port/tests/           計算の一致を確かめるプログラム
```

`shared/` は macOS 版の Swift を C++ に写したものです。対応は次のとおり。

| shared/ | macOS 版 |
|---|---|
| `fsx_color.*` | `Common/ColorTypes.swift`, `Common/Gradient.swift` |
| `fsx_types.*` | `Fractal/FractalTypes.swift` |
| `fsx_render.*` | `Fractal/FormulaEngine.swift` |
| `fsx_nature.*` | `Nature/NatureCatalog.swift`, `Nature/NatureModel.swift` |
| `fsx_library.*` | `Library/LibraryStore.swift` |
| `fsx_l10n.*` | `Common/Localization.swift` |
| `fsx_json.*` | （Swift の `Codable` にあたるもの） |

---

## Windows でのビルド

### 1. 必要なものを入れる

- **Visual Studio 2022**（ワークロード「C++ によるデスクトップ開発」）
- **Qt 6**（[Qt Online Installer](https://www.qt.io/download-qt-installer)）
  - 選ぶもの: `Qt 6.8.x` → `MSVC 2022 64-bit`
  - 個人利用・オープンソースなら **LGPLv3** で無償です

### 2. Qt の場所を教える

環境変数 `QTDIR` に Qt を入れた場所を設定します。

```
QTDIR = C:\Qt\6.8.1\msvc2022_64
```

設定しない場合は `port\vs\Qt.props` の既定値を書き換えてください。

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

## Android でのビルド

画面は Windows / Linux 版とまったく同じ `port/qt` のコードです。
窓が細いときは絵を全面に使い、設定は左から引き出す形に自動で切り替わります
（最小 354 px まで縮むので、縦持ちのスマートフォンに収まります）。
指でつまんで拡大、なぞって移動もできます。

### 用意するもの

Qt のインストーラで次を選びます。

- `Qt 6.8.x` → `Android`
- 「Qt Design Studio」は不要
- Android Studio（SDK / NDK / JDK 17）

Qt Creator の「デバイス」→「Android」で SDK と NDK の場所を設定すると、
足りないものを自動で入れてくれます。

### 建てる

Qt Creator で `port/CMakeLists.txt` を開き、キットに Android (arm64-v8a) を選んでビルドします。
コマンドラインからは次のとおりです。

```sh
~/Qt/6.8.1/android_arm64_v8a/bin/qt-cmake -S port -B build-android \
    -DCMAKE_BUILD_TYPE=Release \
    -DANDROID_SDK_ROOT=$HOME/Android/Sdk \
    -DANDROID_NDK_ROOT=$HOME/Android/Sdk/ndk/26.1.10909125
cmake --build build-android --target apk -j
```

`port/android/AndroidManifest.xml` とアイコンはそのまま使われます。

### Android ならではの注意

| | |
|---|---|
| 速さ | 摂動法の深い拡大は、スマートフォンでは数十秒かかることがあります。「なめらかさ」を 1×1 に落とすと速くなります |
| 保存先 | ライブラリはアプリ専用の場所に入ります。PNG の書き出しは「名前を付けて保存」から選んだ場所に出ます |
| メモリ | 書き出しの大きさを上げすぎるとアプリが落ちます。端末では 4000×3000 くらいまでを目安に |

> ビルドは**まだ確認していません**（この作業環境に Android NDK が無いため）。
> 画面の作り（細い窓での配置・タッチ操作）は Linux 上で確認済みです。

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
生成されるのは `shared/fsx_l10n_table.cpp`（869 項目）です。

---

## 保存データ

お気に入りライブラリの保存形式は macOS 版とそろえてあります。

| | 置き場所 |
|---|---|
| Windows | `%APPDATA%\FractalStudio\Library` |
| Linux | `~/.local/share/FractalStudio/Library` |
| macOS | `~/Library/Application Support/FractalStudio/Library` |

`index.json` は Mac で作ったものをそのまま読めますし、その逆もできます。
移植版がまだ扱わない設定（立体 3D・ブッダブロ・動画）は、読み込んだ内容を
そのまま持ち回して書き戻すので、Windows 版で名前を変えても消えません。

---

## いまできること・まだできないこと

| | 状態 |
|---|---|
| 数式フラクタル（平面 2D） | ○ |
| 着色方式 19 種・配色・仕上げ | ○ |
| 倍精度 / 4 倍精度 / 摂動法の自動切替 | ○ |
| 自然物フラクタル 149 種 | ○ |
| ライブラリ（保存・呼び戻し・書き出し） | ○ |
| 日本語 / English の切り替え | ○ |
| PNG 書き出し（高解像度） | ○ |
| 高低差 3D（レイトレーシング表示） | 計算核は移植済み。画面はこれから |
| 立体 3D（マンデルバルブ等） | これから |
| ブッダブロ | 計算核は移植済み。画面はこれから |
| 動画の書き出し | これから |
| GPU（macOS 版は Metal） | これから。Windows は Vulkan か D3D12 の見込み |

## 操作

| | |
|---|---|
| ☰（絵の左上） | 設定パネルの出し入れ |
| ドラッグ | 表示を動かす |
| ホイール | 拡大・縮小（マウスの位置を中心に） |
| つまむ | 拡大・縮小（タッチ画面） |
| Alt + クリック | その点をジュリア集合の c にする |
| Ctrl + S | PNG で保存 |
| Ctrl + D | ライブラリに保存 |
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
