// 立体の描き方が GPU と CPU で同じになるかを確かめる（開発用）
//     ./fsx_space [出力フォルダ]          OpenGL
//     FSX_GLES=1 ./fsx_space            OpenGL ES（Android と同じ）
// 0 一致、1 食い違い、3 GPU が使えない（CPU で描いた）
#include <QGuiApplication>

#include "selftest.h"

int main(int argc, char **argv) {
    Q_INIT_RESOURCE(resources);
    QGuiApplication app(argc, argv);
    SpaceGL::shared().prepare();
    SpaceGL::shared().setForced(true);
    glprobe::run();
    const int bad = selftest::space(1200, 300, argc > 1 ? QString::fromLocal8Bit(argv[1]) : QString());
    SpaceGL::shared().shutdown();
    return bad < 0 ? 3 : bad ? 1 : 0;
}
