// 短い動画を実際に書き出してみる（開発用）
//     ./fsx_movie 出力先.mp4 [表示方式 0-3] [幅] [高さ] [秒] [hevc]
#include <QGuiApplication>
#include <cstdlib>

#include "selftest.h"

int main(int argc, char **argv) {
    Q_INIT_RESOURCE(resources);
    QGuiApplication app(argc, argv);
    if (argc < 2) return 2;
    SpaceGL::shared().prepare();
    const bool ok = selftest::movie(QString::fromLocal8Bit(argv[1]), argc > 2 ? atoi(argv[2]) : 0, argc > 3 ? atoi(argv[3]) : 320,
                                    argc > 4 ? atoi(argv[4]) : 180, argc > 5 ? atof(argv[5]) : 1, argc > 6 && QString(argv[6]) == "hevc");
    SpaceGL::shared().shutdown();
    return ok ? 0 : 1;
}
