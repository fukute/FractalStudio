// 画面の見た目を確かめるための小さなプログラム（開発用）。
// 窓を作って少し待ち、そのまま PNG に落として終わる。
// 画面の無い環境でも動く:
//     QT_QPA_PLATFORM=offscreen ./fsx_shot out.png [ja|en] [tab]
#include <QApplication>
#include <QPixmap>
#include <QTimer>
#include <QFile>
#include <QTabWidget>
#include <cstdio>

#include "MainWindow.h"
#include "fsx_l10n.h"
#include "fsx_nature.h"

int main(int argc, char **argv) {
    Q_INIT_RESOURCE(resources);
    QApplication app(argc, argv);
    QApplication::setOrganizationName("FractalStudio");
    QApplication::setApplicationName("FractalStudioShot");

    QString out = argc > 1 ? argv[1] : "shot.png";
    QString lang = argc > 2 ? argv[2] : "ja";
    int tab = argc > 3 ? atoi(argv[3]) : 0;
    int waitMs = argc > 4 ? atoi(argv[4]) : 2500;

    fsx::setLanguage(fsx::languageFromCode(lang.toUtf8().constData(), fsx::Lang::JA));

    QFile f(":/NatureCatalog.json");
    if (f.open(QIODevice::ReadOnly)) {
        QByteArray d = f.readAll();
        fsx::NatureCatalog::loadText(std::string(d.constData(), size_t(d.size())));
    }
    std::printf("catalog: %s\n", fsx::NatureCatalog::loaded() ? "ok" : "NG");

    MainWindow w;
    w.resize(1400, 900);
    w.show();
    if (auto *tabs = w.findChild<QTabWidget *>()) tabs->setCurrentIndex(tab);

    QTimer::singleShot(waitMs, &app, [&] {
        QPixmap p = w.grab();
        if (p.save(out, "PNG")) std::printf("saved %s (%dx%d)\n", out.toUtf8().constData(), p.width(), p.height());
        else std::printf("save failed\n");
        app.quit();
    });
    return app.exec();
}
