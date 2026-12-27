// 画面の見た目を確かめるための小さなプログラム（開発用）。
// 窓を作って少し待ち、そのまま PNG に落として終わる。
// 画面の無い環境でも動く:
//     QT_QPA_PLATFORM=offscreen ./fsx_shot out.png [ja|en] [tab] [待つミリ秒] [幅] [高さ] [open か -] [表示方式 0-3] [種類・スタイル] [設定を何画素下げるか]
#include <QApplication>
#include <QPixmap>
#include <QTimer>
#include <QFile>
#include <QScrollArea>
#include <QScrollBar>
#include <QTabWidget>
#include <cstdio>

#include "DrawerLayout.h"
#include "MainWindow.h"
#include "TouchUI.h"
#include "fsx_l10n.h"
#include "fsx_nature.h"

int main(int argc, char **argv) {
    Q_INIT_RESOURCE(resources);
    QApplication app(argc, argv);
    setupTouchApp();   // FSX_TOUCH=1 で Android の見た目
    QApplication::setOrganizationName("FractalStudio");
    QApplication::setApplicationName("FractalStudioShot");

    QString out = argc > 1 ? argv[1] : "shot.png";
    QString lang = argc > 2 ? argv[2] : "ja";
    int tab = argc > 3 ? atoi(argv[3]) : 0;
    int waitMs = argc > 4 ? atoi(argv[4]) : 2500;
    int winW = argc > 5 ? atoi(argv[5]) : 1400;
    int winH = argc > 6 ? atoi(argv[6]) : 900;

    fsx::setLanguage(fsx::languageFromCode(lang.toUtf8().constData(), fsx::Lang::JA));

    QFile f(":/NatureCatalog.json");
    if (f.open(QIODevice::ReadOnly)) {
        QByteArray d = f.readAll();
        fsx::NatureCatalog::loadText(std::string(d.constData(), size_t(d.size())));
    }
    std::printf("catalog: %s\n", fsx::NatureCatalog::loaded() ? "ok" : "NG");

    MainWindow w;
    w.resize(winW, winH);
    w.show();
    if (auto *tabs = w.findChild<QTabWidget *>()) {
        tabs->setCurrentIndex(tab);
        // いちばん細くできる幅を見る（スマートフォンに収まるかの確認）
        for (int i = 0; i < tabs->count(); i++)
            std::printf("tab %d min width = %d\n", i, tabs->widget(i)->minimumSizeHint().width());
        std::printf("window min width = %d\n", w.minimumSizeHint().width());
    }

    if (argc > 8) {
        auto *pane = w.findChild<FractalPane *>();
        fsx::Snapshot s = pane->snapshot();
        s.mode = fsx::Mode(atoi(argv[8]));
        const int k = argc > 9 ? atoi(argv[9]) : -1;
        if (k >= 0 && s.mode == fsx::Mode::Relief) fsx::applyReliefStyle(k, s.relief, s.reliefCamera, s.colors, s.gradient);
        if (k >= 0 && s.mode == fsx::Mode::Buddha) fsx::applyBuddhaPreset(k, s.buddha);
        if (k >= 0 && s.mode == fsx::Mode::Space) {
            s.settings3D.type = fsx::SpaceType(k);
            s.settings3D.maxIter = fsx::spaceDefaultIter(s.settings3D.type);
            s.camera = fsx::spaceDefaultCamera(s.settings3D.type);
        }
        pane->applySnapshot(s);
    }
    const int scrollTo = argc > 10 ? atoi(argv[10]) : 0;

    bool openDrawer = (argc > 7 && QString(argv[7]) == "open");

    QTimer::singleShot(waitMs, &app, [&] {
        w.resize(winW, winH);   // 文字が入ってから、もう一度その大きさにしてみる
        if (openDrawer) {
            // 設定の引き出しを開けた状態を見る
            for (auto *d : w.findChildren<DrawerLayout *>()) {
                if (d->isVisible()) d->setOpen(true);
            }
            QCoreApplication::processEvents();
        }
        if (scrollTo) {
            w.findChild<FractalPane *>()->findChild<QScrollArea *>()->verticalScrollBar()->setValue(scrollTo);
            QCoreApplication::processEvents();
        }
        std::printf("actual %dx%d  min=%d\n", w.width(), w.height(), w.minimumSizeHint().width());
        // どの部品が幅を決めているかを見る
        for (QWidget *c : w.findChildren<QWidget *>()) {
            int mw = c->minimumSizeHint().width();
            if (mw > 300)
                std::printf("  %-18s %-22s min=%d  %s\n", c->metaObject()->className(),
                            c->objectName().toUtf8().constData(), mw,
                            c->property("title").toString().toUtf8().constData());
        }
        QPixmap p = w.grab();
        if (p.save(out, "PNG")) std::printf("saved %s (%dx%d)\n", out.toUtf8().constData(), p.width(), p.height());
        else std::printf("save failed\n");
        app.quit();
    });
    return app.exec();
}
