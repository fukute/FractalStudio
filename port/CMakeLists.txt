# Fractal Studio ― Windows / Linux 版（Qt Widgets）
#
# Visual Studio は .sln を開いてもよいし（port/vs/FractalStudio.sln）、
# この CMakeLists.txt を「フォルダーを開く」で読んでもよい。
# Linux では
#     cmake -S port -B build -DCMAKE_BUILD_TYPE=Release
#     cmake --build build -j
#
# 計算部分は macOS 版と同じ C のソースをそのまま使う。
# MSVC の C コンパイラは C99 の複素数に対応していないので、C コアは C++ として
# ビルドする（結果が変わらないことは port/tests/parity.c で確認している）。

cmake_minimum_required(VERSION 3.19)
project(FractalStudio VERSION 1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_INCLUDE_CURRENT_DIR ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

find_package(QT NAMES Qt6 Qt5 REQUIRED COMPONENTS Widgets)
find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Widgets)

set(ROOT ${CMAKE_CURRENT_SOURCE_DIR}/..)
set(CORE ${ROOT}/FractalStudio/Core)
set(SHARED ${ROOT}/shared)
set(QTDIR_SRC ${CMAKE_CURRENT_SOURCE_DIR}/qt)

# ---------------------------------------------------------------- 処理系ごとの設定
# add_compile_options は「この後に作る」ライブラリにしか効かないので、最初に書いておく
if(MSVC)
    # /utf-8      ソースは UTF-8。日本語の文字列をそのまま書いている
    # /fp:precise 計算結果を macOS 版と一致させるため、浮動小数点を勝手に
    #             まとめ直させない（/fp:fast は使わない）
    # /bigobj     formula.c が大きい
    add_compile_options(/utf-8 /fp:precise /bigobj /W3)
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS _USE_MATH_DEFINES)
else()
    # 掛け算と足し算を 1 命令にまとめさせない。arm64 では既定でまとめられてしまい、
    # 深い拡大で使う「倍精度を 2 つ組み合わせた計算」の前提が崩れる
    add_compile_options(-ffp-contract=off)
endif()
if(ANDROID)
    # Android の本体は .so なので、計算部分もそこに入れられる形にする
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)
endif()

# ---------------------------------------------------------------- 計算核（C コア）
# 拡張子は .c だが C++ としてビルドする
set(CORE_SOURCES
    ${CORE}/formula.c
    ${CORE}/fc_util.c
    ${CORE}/heightfield.c
    ${CORE}/nature.c
    ${CORE}/n_terrain.c
    ${CORE}/n_plants.c
    ${CORE}/n_sky.c
    ${CORE}/n_nebula.c
    ${CORE}/n_misc.c
)
set_source_files_properties(${CORE_SOURCES} PROPERTIES LANGUAGE CXX)

add_library(fccore STATIC ${CORE_SOURCES})
target_include_directories(fccore PUBLIC ${CORE})
target_compile_features(fccore PUBLIC cxx_std_17)

# ---------------------------------------------------------------- 共有レイヤ
add_library(fsx STATIC
    ${SHARED}/fsx_color.cpp
    ${SHARED}/fsx_types.cpp
    ${SHARED}/fsx_render.cpp
    ${SHARED}/fsx_modes.cpp
    ${SHARED}/fsx_relief.cpp
    ${SHARED}/fsx_buddha.cpp
    ${SHARED}/fsx_space.cpp
    ${SHARED}/fsx_zoom.cpp
    ${SHARED}/fsx_scene.cpp
    ${SHARED}/fsx_json.cpp
    ${SHARED}/fsx_nature.cpp
    ${SHARED}/fsx_library.cpp
    ${SHARED}/fsx_l10n.cpp
    ${SHARED}/fsx_l10n_table.cpp
)
target_include_directories(fsx PUBLIC ${SHARED} ${CORE})
target_link_libraries(fsx PUBLIC fccore)

# ---------------------------------------------------------------- 本体
set(UI_SOURCES
    ${QTDIR_SRC}/MainWindow.cpp
    ${QTDIR_SRC}/FractalPane.cpp
    ${QTDIR_SRC}/FractalExport.cpp
    ${QTDIR_SRC}/FractalWorker.cpp
    ${QTDIR_SRC}/ModePanels.cpp
    ${QTDIR_SRC}/FormBuilder.cpp
    ${QTDIR_SRC}/SpaceGL.cpp
    ${QTDIR_SRC}/VideoWriter.cpp
    ${QTDIR_SRC}/VideoWriterWin.cpp
    ${QTDIR_SRC}/VideoWriterAndroid.cpp
    ${QTDIR_SRC}/KeepAwake.cpp
    ${QTDIR_SRC}/NaturePane.cpp
    ${QTDIR_SRC}/LibraryPane.cpp
    ${QTDIR_SRC}/LibraryShare.cpp
    ${QTDIR_SRC}/FavoriteButton.cpp
    ${QTDIR_SRC}/ImageView.cpp
    ${QTDIR_SRC}/GradientBar.cpp
    ${QTDIR_SRC}/Controls.cpp
    ${QTDIR_SRC}/DrawerLayout.cpp
    ${QTDIR_SRC}/InfoOverlay.cpp
    ${QTDIR_SRC}/CameraOverlay.cpp
    ${QTDIR_SRC}/BusyDialog.cpp
    ${QTDIR_SRC}/TouchUI.cpp
    ${QTDIR_SRC}/Tr.cpp
    ${QTDIR_SRC}/MainWindow.h
    ${QTDIR_SRC}/FractalPane.h
    ${QTDIR_SRC}/FractalWorker.h
    ${QTDIR_SRC}/NaturePane.h
    ${QTDIR_SRC}/LibraryPane.h
    ${QTDIR_SRC}/LibraryShare.h
    ${QTDIR_SRC}/FavoriteButton.h
    ${QTDIR_SRC}/ImageView.h
    ${QTDIR_SRC}/GradientBar.h
    ${QTDIR_SRC}/Controls.h
    ${QTDIR_SRC}/DrawerLayout.h
    ${QTDIR_SRC}/InfoOverlay.h
    ${QTDIR_SRC}/CameraOverlay.h
    ${QTDIR_SRC}/BusyDialog.h
    ${QTDIR_SRC}/TouchUI.h
    ${QTDIR_SRC}/Tr.h
    ${QTDIR_SRC}/resources.qrc
)

# 画面の部分はライブラリにしておく（確認用のプログラムからも使うため）
add_library(fsxqt STATIC ${UI_SOURCES})
target_include_directories(fsxqt PUBLIC ${QTDIR_SRC} ${SHARED} ${CORE})
target_link_libraries(fsxqt PUBLIC fsx Qt${QT_VERSION_MAJOR}::Widgets)
# 動画の書き出しに使う、OS に付いている部品
if(WIN32)
    target_link_libraries(fsxqt PUBLIC mfplat mfreadwrite mfuuid ole32)
    if(MSVC)
        # Windows の「N」版には無い部品なので、動画を書き出すときに初めて読み込む
        # （ふつうにつなぐと、無いパソコンではアプリが起動しなくなる）
        target_link_libraries(fsxqt PUBLIC delayimp)
        target_link_options(fsxqt INTERFACE /DELAYLOAD:mfplat.dll /DELAYLOAD:mfreadwrite.dll)
    endif()
elseif(ANDROID)
    target_link_libraries(fsxqt PUBLIC mediandk)
endif()

set(APP_EXTRA "")
if(WIN32)
    # 実行ファイルに埋め込むアイコン
    set(APP_EXTRA ${CMAKE_CURRENT_SOURCE_DIR}/vs/FractalStudio.rc)
endif()

if(ANDROID AND QT_VERSION_MAJOR GREATER_EQUAL 6)
    # Android は APK を組み立てる必要があるので、Qt の仕組みに任せる
    if(COMMAND qt_policy)
        qt_policy(SET QTP0002 NEW)   # 下のパスの書き方は新しい決まりに合っている
    endif()
    qt_add_executable(FractalStudio MANUAL_FINALIZATION ${QTDIR_SRC}/main.cpp)
    target_link_libraries(FractalStudio PRIVATE fsxqt)
    set_target_properties(FractalStudio PROPERTIES
        QT_ANDROID_PACKAGE_SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/android
        QT_ANDROID_TARGET_SDK_VERSION 34
        QT_ANDROID_MIN_SDK_VERSION 28
        QT_ANDROID_VERSION_NAME "1.0"
        QT_ANDROID_VERSION_CODE 1
        QT_ANDROID_LEGACY_PACKAGING TRUE)
    qt_finalize_executable(FractalStudio)
else()
    add_executable(FractalStudio WIN32 ${QTDIR_SRC}/main.cpp ${APP_EXTRA})
    target_link_libraries(FractalStudio PRIVATE fsxqt)
endif()

# 端末の部品（GPU・動画の変換器）を起動のあとに自分で試す、確認用のアプリにする。
# 配布するものには入れない（.github/workflows/check.yml だけが使う）
option(FSX_SELFTEST "起動のあとに自分で確認を走らせる" $ENV{FSX_SELFTEST})
if(FSX_SELFTEST)
    target_compile_definitions(FractalStudio PRIVATE FSX_SELFTEST)
endif()

# ---------------------------------------------------------------- C コアに渡すもの
if(MSVC)
    # C コアの pthread / 原子操作 / __thread を Win32 に写す
    target_compile_options(fccore PRIVATE /FI${CMAKE_CURRENT_SOURCE_DIR}/fc_port.h)
    # <pthread.h> / <unistd.h> は MSVC に無いので、空のものを置いて行を通す
    target_include_directories(fccore PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/msvc_stubs)
else()
    find_package(Threads REQUIRED)
    target_link_libraries(fccore PUBLIC Threads::Threads)
    if(NOT APPLE)
        target_link_libraries(fccore PUBLIC m)
    endif()
endif()

# ---------------------------------------------------------------- 検査用
if(ANDROID)
    set(FSX_BUILD_TESTS OFF CACHE BOOL "" FORCE)
endif()
option(FSX_BUILD_TESTS "計算の一致を確かめる小さなプログラムも作る" OFF)
if(FSX_BUILD_TESTS)
    add_executable(fsx_parity ${CMAKE_CURRENT_SOURCE_DIR}/tests/parity.c)
    set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/tests/parity.c PROPERTIES LANGUAGE CXX)
    target_link_libraries(fsx_parity PRIVATE fccore)

    add_executable(fsx_render_cli ${CMAKE_CURRENT_SOURCE_DIR}/tests/render_cli.cpp)
    target_link_libraries(fsx_render_cli PRIVATE fsx)

    # 画面の見た目を PNG に落とす（画面の無い環境でも動く）
    add_executable(fsx_shot ${CMAKE_CURRENT_SOURCE_DIR}/tests/shot.cpp)
    target_link_libraries(fsx_shot PRIVATE fsxqt)

    # 立体の GPU と CPU の一致、動画の書き出し
    add_executable(fsx_space ${CMAKE_CURRENT_SOURCE_DIR}/tests/space.cpp)
    target_link_libraries(fsx_space PRIVATE fsxqt)
    add_executable(fsx_movie ${CMAKE_CURRENT_SOURCE_DIR}/tests/movie.cpp)
    target_link_libraries(fsx_movie PRIVATE fsxqt)

    # 指の操作（FSX_TOUCH=1 を付けて実行する）
    find_package(Qt${QT_VERSION_MAJOR} QUIET COMPONENTS Test)
    if(TARGET Qt6::Test)
        add_executable(fsx_touch ${CMAKE_CURRENT_SOURCE_DIR}/tests/touch.cpp)
        target_link_libraries(fsx_touch PRIVATE fsxqt Qt6::Test)
        # マウスの操作
        add_executable(fsx_mouse ${CMAKE_CURRENT_SOURCE_DIR}/tests/mouse.cpp)
        target_link_libraries(fsx_mouse PRIVATE fsxqt Qt6::Test)
        # 保存ボタンから実際のファイルまで
        add_executable(fsx_save ${CMAKE_CURRENT_SOURCE_DIR}/tests/save.cpp)
        target_link_libraries(fsx_save PRIVATE fsxqt Qt6::Test)
        # お気に入りの追加と、端末どうしの共有
        add_executable(fsx_share ${CMAKE_CURRENT_SOURCE_DIR}/tests/share.cpp)
        target_link_libraries(fsx_share PRIVATE fsxqt Qt6::Test)
    endif()
endif()

# ---------------------------------------------------------------- 配布
if(WIN32)
    # windeployqt で Qt の DLL を実行ファイルの隣に集める
    find_program(WINDEPLOYQT windeployqt HINTS ${Qt${QT_VERSION_MAJOR}_DIR}/../../../bin)
    if(WINDEPLOYQT)
        add_custom_target(deploy
            COMMAND ${WINDEPLOYQT} --release --no-translations
                    $<TARGET_FILE:FractalStudio>
            DEPENDS FractalStudio
            COMMENT "Qt の DLL を集めています")
    endif()
endif()

if(NOT ANDROID)
    install(TARGETS FractalStudio RUNTIME DESTINATION bin)
endif()

# Qt を入れていないパソコンでも動く形にまとめる（配布用。.github/workflows/release.yml が使う）
#     cmake -S port -B build -DFSX_BUNDLE_QT=ON …
#     cmake --build build
#     cmake --install build --prefix FractalStudio
option(FSX_BUNDLE_QT "cmake --install のときに Qt の部品も一緒に入れる（Qt 6.5 以上）" OFF)
if(FSX_BUNDLE_QT AND NOT ANDROID)
    if(QT_VERSION VERSION_LESS 6.5)
        message(FATAL_ERROR "FSX_BUNDLE_QT には Qt 6.5 以上が必要です（見つかったのは ${QT_VERSION}）")
    endif()
    if(UNIX AND NOT APPLE)
        # 隣の lib フォルダにある Qt を使う
        set_target_properties(FractalStudio PROPERTIES INSTALL_RPATH "$ORIGIN/../lib")
    endif()
    qt_generate_deploy_app_script(TARGET FractalStudio OUTPUT_SCRIPT deploy_script NO_TRANSLATIONS)
    install(SCRIPT ${deploy_script})
    install(FILES ${ROOT}/LICENSE DESTINATION licenses RENAME LICENSE.txt)
    install(DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/licenses/ DESTINATION licenses)
    if(MSVC)
        # Visual C++ の部品（入っていないパソコンのために隣に置く）
        set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION bin)
        include(InstallRequiredSystemLibraries)
    endif()
endif()

if(UNIX AND NOT APPLE AND NOT ANDROID)
    # デスクトップ環境のメニューとアイコン
    install(FILES ${CMAKE_CURRENT_SOURCE_DIR}/linux/fractalstudio.desktop
            DESTINATION share/applications)
    install(FILES ${CMAKE_CURRENT_SOURCE_DIR}/assets/icon512.png
            DESTINATION share/icons/hicolor/512x512/apps
            RENAME fractalstudio.png)
    install(FILES ${CMAKE_CURRENT_SOURCE_DIR}/assets/icon.png
            DESTINATION share/icons/hicolor/256x256/apps
            RENAME fractalstudio.png)
endif()
