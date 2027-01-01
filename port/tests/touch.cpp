// 指の操作の確認（開発用）。画面の無い環境でも動く:
//     FSX_TOUCH=1 QT_QPA_PLATFORM=offscreen ./fsx_touch
// Pixel 4 と同じ大きさ（393×805）の窓に、指の動きを送って結果を調べる。
#include <QAbstractItemView>
#include <QApplication>
#include <QCheckBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QListWidget>
#include <QMenu>
#include <QPointingDevice>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QScroller>
#include <QSignalSpy>
#include <QSlider>
#include <QTabWidget>
#include <QTest>
#include <QToolButton>
#include <cmath>
#include <cstdio>

#include "Controls.h"
#include "DrawerLayout.h"
#include "GradientBar.h"
#include "ImageView.h"
#include "MainWindow.h"
#include "TouchUI.h"
#include "fsx_l10n.h"
#include "fsx_nature.h"

static QPointingDevice *dev;
static int bad = 0;
static void check(bool ok, const char *what) {
    std::printf("%s  %s\n", ok ? "ok  " : "NG  ", what);
    std::fflush(stdout);
    if (!ok) bad++;
}

static void tap(QWidget *w, QPoint p, int holdMs = 40) {
    QTest::touchEvent(w->window(), dev).press(0, w->mapTo(w->window(), p));
    QTest::qWait(holdMs);
    QTest::touchEvent(w->window(), dev).release(0, w->mapTo(w->window(), p));
    QTest::qWait(30);
}
static void tapC(QWidget *w) { tap(w, w->rect().center()); }

static void drag(QWidget *w, QPoint a, QPoint b, int steps = 12) {
    QWidget *W = w->window();
    QPoint A = w->mapTo(W, a), B = w->mapTo(W, b);
    QTest::touchEvent(W, dev).press(0, A);
    QTest::qWait(20);
    for (int i = 1; i <= steps; i++) {
        QTest::touchEvent(W, dev).move(0, A + (B - A) * i / steps);
        QTest::qWait(12);
    }
    QTest::qWait(150);   // 止めてから離す（勢いで滑らないように）
    QTest::touchEvent(W, dev).release(0, B);
    QTest::qWait(60);
}

/// 2 本指。a0→a1 と b0→b1
static void pinch(QWidget *w, QPoint a0, QPoint b0, QPoint a1, QPoint b1, int steps = 12) {
    QWidget *W = w->window();
    auto M = [&](QPoint p) { return w->mapTo(W, p); };
    QTest::touchEvent(W, dev).press(0, M(a0)).press(1, M(b0));
    QTest::qWait(15);
    for (int i = 1; i <= steps; i++) {
        QTest::touchEvent(W, dev).move(0, M(a0 + (a1 - a0) * i / steps)).move(1, M(b0 + (b1 - b0) * i / steps));
        QTest::qWait(10);
    }
    QTest::touchEvent(W, dev).release(0, M(a1)).release(1, M(b1));
    QTest::qWait(30);
}

struct Pt { double x, y; };
static Pt planeAt(FractalPane *f, ImageView *v, QPoint p) {
    fsx::Region2D r = f->snapshot().region;
    double sy = r.scale * v->height() / v->width();
    return {r.cxDouble() + (double(p.x()) / v->width() - 0.5) * r.scale,
            r.cyDouble() + (0.5 - double(p.y()) / v->height()) * sy};
}
static bool near(Pt a, Pt b, double tol) { return std::hypot(a.x - b.x, a.y - b.y) < tol; }

int main(int argc, char **argv) {
    Q_INIT_RESOURCE(resources);
    QApplication app(argc, argv);
    QApplication::setOrganizationName("FractalStudio");
    QApplication::setApplicationName("FractalStudioTouch");
    if (!isTouchUI()) { std::printf("FSX_TOUCH=1 を付けて実行してください\n"); return 2; }
    setupTouchApp();
    fsx::setLanguage(fsx::Lang::JA);
    dev = QTest::createTouchDevice();
    QFile cat(":/NatureCatalog.json");
    if (cat.open(QIODevice::ReadOnly)) {
        QByteArray d = cat.readAll();
        fsx::NatureCatalog::loadText(std::string(d.constData(), size_t(d.size())));
    }

    MainWindow w;
    w.resize(393, 805);
    w.show();
    QTest::qWait(1500);
    auto *tabs = w.findChild<QTabWidget *>();
    auto *pane = w.findChild<FractalPane *>();
    auto *view = pane->findChild<ImageView *>();
    check(!view->image().isNull(), "起動して絵が出る");
    std::printf("      絵の画素 %dx%d / 部品 %dx%d\n", view->image().width(), view->image().height(), view->width(), view->height());

    // ---- 1 本指で移動
    QPoint a(200, 300), b(260, 380);
    Pt pa = planeAt(pane, view, a);
    double tol = pane->snapshot().region.scale / view->width() * 1.5;
    drag(view, a, b);
    check(near(planeAt(pane, view, b), pa, tol), "1 本指：触れた点が指に付いてくる");

    // ---- つまんで拡大（指の間の点が中心、しかも移動しながら）
    double s0 = pane->snapshot().region.scale;
    QPoint m0(150, 420), m1(190, 400);
    Pt pm = planeAt(pane, view, m0);
    pinch(view, m0 + QPoint(-30, -40), m0 + QPoint(30, 40), m1 + QPoint(-75, -100), m1 + QPoint(75, 100));
    double s1 = pane->snapshot().region.scale;
    std::printf("      倍率 %.3f\n", s0 / s1);
    check(std::fabs(s0 / s1 - 2.5) < 0.05, "つまむ：指の開きどおりの倍率");
    check(near(planeAt(pane, view, m1), pm, s1 / view->width() * 2), "つまむ：指の間の点が中心のまま");

    // ---- 2 本指で移動だけ
    pm = planeAt(pane, view, m0);
    pinch(view, m0 + QPoint(-40, 0), m0 + QPoint(40, 0), m1 + QPoint(-40, 0), m1 + QPoint(40, 0));
    check(std::fabs(pane->snapshot().region.scale / s1 - 1) < 0.01 && near(planeAt(pane, view, m1), pm, s1 / view->width() * 2),
          "2 本指でなぞると移動だけ");

    // ---- 1 回たたく・2 回たたく・2 本指でたたく
    s1 = pane->snapshot().region.scale;
    QTest::qWait(400);
    tap(view, QPoint(120, 500));
    QTest::qWait(500);
    check(pane->snapshot().region.scale == s1, "1 回たたいても何も起きない");
    Pt pt = planeAt(pane, view, QPoint(120, 500));
    tap(view, QPoint(120, 500));
    tap(view, QPoint(122, 501));
    check(std::fabs(s1 / pane->snapshot().region.scale - 2) < 1e-6 && near(planeAt(pane, view, QPoint(122, 501)), pt, s1 / view->width() * 3),
          "2 回たたくと、その点を中心に 2 倍");
    QTest::qWait(400);
    s1 = pane->snapshot().region.scale;
    QTest::touchEvent(&w, dev).press(0, view->mapTo(&w, QPoint(150, 300)));
    QTest::qWait(20);
    QTest::touchEvent(&w, dev).stationary(0).press(1, view->mapTo(&w, QPoint(230, 330)));
    QTest::qWait(60);
    QTest::touchEvent(&w, dev).release(0, view->mapTo(&w, QPoint(150, 300))).stationary(1);
    QTest::touchEvent(&w, dev).release(1, view->mapTo(&w, QPoint(230, 330)));
    QTest::qWait(30);
    check(std::fabs(pane->snapshot().region.scale / s1 - 2) < 1e-6, "2 本指でたたくと 1/2");

    // ---- 長押し
    Pt pj = planeAt(pane, view, QPoint(200, 400));
    tap(view, QPoint(200, 400), 600);
    fsx::Settings2D st = pane->snapshot().settings;
    check(st.julia && std::hypot(st.cRe - pj.x, st.cIm - pj.y) < 1e-9, "長押しでその点のジュリア集合");
    auto *juliaBox = pane->findChild<QCheckBox *>("juliaBox");
    juliaBox->setChecked(false);

    // ---- 動かした後の絵が、見せていた位置と合う（静止画との差を見る）
    pane->resetView();
    QTest::qWait(1500);
    drag(view, QPoint(200, 300), QPoint(250, 350));
    QImage held = view->grab().toImage();
    QTest::qWait(1500);
    QImage fresh = view->grab().toImage();
    double diff = 0; int n = 0;
    for (int y = 450; y < held.height() - 10; y += 7)
        for (int x = 160; x < held.width() - 10; x += 7) {
            diff += std::abs(qGray(held.pixel(x, y)) - qGray(fresh.pixel(x, y)));
            n++;
        }
    std::printf("      指を離した直後と、計算し直した後の差 %.2f / 255\n", diff / n);
    check(diff / n < 6, "指を離しても絵が飛ばない");

    // ---- 情報の ▼ と 設定の ☰
    QToolButton *info = nullptr;
    for (auto *q : view->findChildren<QToolButton *>()) if (q->objectName() != "cameraButton") info = q;
    QString before = info->text();
    tapC(info);
    check(info->text() != before, "▼ を指で押せる");
    tapC(info);
    DrawerLayout *drawer = pane->drawer();
    tapC(drawer->toggleButton());
    check(drawer->isOpen(), "☰ を指で押せる");
    QTest::qWait(100);

    // ---- 引き出しの中
    auto *area = pane->findChild<QScrollArea *>();
    auto *bar = area->verticalScrollBar();
    ParamSlider *ps = nullptr;
    for (auto *q : area->findChildren<ParamSlider *>())      // いちばん上にあるもの
        if (q->isEnabled() && q->isVisible() && (!ps || q->mapTo(area->widget(), QPoint()).y() < ps->mapTo(area->widget(), QPoint()).y())) ps = q;
    auto *sl = ps->findChild<QSlider *>();
    area->ensureWidgetVisible(ps, 0, 200);
    QTest::qWait(50);
    double v0 = ps->value();
    int b0 = bar->value();
    QPoint h(sl->width() / 2, sl->height() / 2);
    drag(sl, h, h + QPoint(6, -160));
    std::printf("      縦になぞる：値 %.3f→%.3f 位置 %d→%d\n", v0, ps->value(), b0, bar->value());
    check(ps->value() == v0 && bar->value() > b0 + 100, "スライダの上から縦になぞると、値は変わらず画面が動く");
    area->ensureWidgetVisible(ps, 0, 200);
    QTest::qWait(400);
    v0 = ps->value(); b0 = bar->value();
    drag(sl, h, h + QPoint(100, 5));
    std::printf("      横になぞる：値 %.3f→%.3f 位置 %d→%d\n", v0, ps->value(), b0, bar->value());
    check(ps->value() > v0 && bar->value() == b0, "横になぞると値だけが変わる");
    // 続けざまになぞる（2 回目がダブルクリック扱いになると、値が変わってしまう）
    bar->setValue(0);
    QTest::qWait(400);
    v0 = ps->value();
    for (int k = 0; k < 3; k++) {
        QPoint A = area->viewport()->mapFromGlobal(sl->mapToGlobal(h));
        QWidget *vp = area->viewport();
        QTest::touchEvent(&w, dev).press(0, vp->mapTo(&w, A));
        for (int i = 1; i <= 6; i++) {
            QTest::qWait(8);
            QTest::touchEvent(&w, dev).move(0, vp->mapTo(&w, A - QPoint(0, i * 14)));
        }
        QTest::touchEvent(&w, dev).release(0, vp->mapTo(&w, A - QPoint(0, 84)));
        QTest::qWait(40);
    }
    QTest::qWait(900);
    std::printf("      続けて 3 回なぞる：値 %.3f→%.3f 位置 %d\n", v0, ps->value(), bar->value());
    QScroller::scroller(area->viewport())->stop();
    check(ps->value() == v0 && bar->value() > 250, "続けざまになぞっても値は変わらない");
    bar->setValue(0);
    QTest::qWait(400);

    auto *jb = juliaBox;
    bool c0 = jb->isChecked();
    tap(jb, QPoint(12, jb->height() / 2));
    QTest::qWait(100);
    check(jb->isChecked() != c0, "チェックを指で押せる");
    jb->setChecked(c0);

    // ---- 選択肢の一覧
    auto *cb = area->findChildren<ChoiceBox *>().first();
    tapC(cb);
    QTest::qWait(400);
    QAbstractItemView *lv = cb->view();
    check(lv->isVisible(), "選択肢を指で開ける");
    if (lv->isVisible()) {
        int s = lv->verticalScrollBar()->value();
        drag(lv->viewport(), QPoint(80, lv->viewport()->height() - 30), QPoint(84, lv->viewport()->height() - 170));
        std::printf("      一覧の大きさ %dx%d 位置 %d→%d\n", lv->window()->width(), lv->window()->height(), s, lv->verticalScrollBar()->value());
        check(lv->isVisible(), "一覧をなぞっても閉じない");
        if (lv->isVisible()) {
            check(lv->verticalScrollBar()->maximum() == 0 || lv->verticalScrollBar()->value() > s + 80, "一覧をなぞって動かせる");
            QTest::qWait(300);
            QModelIndex ix = lv->indexAt(QPoint(80, 100));
            tap(lv->viewport(), QPoint(80, 100));
            QTest::qWait(300);
            check(!lv->isVisible() && cb->currentIndex() == ix.row(), "一覧から指で選べる");
        }
    }

    // ---- 表示方式：高低差・立体・ブッダブロ
    {
        drawer->setOpen(false);
        auto *mode = pane->findChild<ChoiceBox *>("modeBox");
        auto wait = [&](int ms) { for (int i = 0; i < ms / 50; i++) QTest::qWait(50); };
        auto same = [](const fsx::Camera3D &x, const fsx::Camera3D &y) { return x == y; };

        // 右下のアイコンで出す、カメラの距離と視野角のスライダ
        auto *camButton = view->findChild<QToolButton *>("cameraButton");
        auto *camPanel = view->findChild<QWidget *>("cameraPanel");
        auto *camDist = view->findChild<QSlider *>("cameraDistance");
        auto *camFov = view->findChild<QSlider *>("cameraFov");
        mode->setCurrentIndex(0);   // 前の確認で、ほかの表示方式になっていることがある
        check(!camButton->isVisible() && !camPanel->isVisible(), "平面ではカメラのアイコンを出さない");
        auto slide = [&](QSlider *sl, double from, double to) {
            const int W = sl->width(), y = sl->height() / 2;
            drag(sl, QPoint(int(W * from), y), QPoint(int(W * to), y));
        };
        auto place = [](const QSlider *sl) { return double(sl->value() - sl->minimum()) / (sl->maximum() - sl->minimum()); };

        mode->setCurrentIndex(1);
        wait(3000);
        {
            const fsx::Snapshot s0 = pane->snapshot();
            if (camPanel->isVisible()) tapC(camButton);
            check(camButton->isVisible() && !camPanel->isVisible(), "高低差：カメラのアイコンがある");
            tapC(camButton);
            check(camPanel->isVisible() && view->rect().contains(camPanel->geometry()), "指で押すとスライダが出る");
            view->grab().save("camera.png");
            slide(camDist, place(camDist), place(camDist) - 0.2);
            slide(camFov, place(camFov), place(camFov) + 0.3);
            const fsx::Snapshot s1 = pane->snapshot();
            std::printf("      距離 %.3f→%.3f  視野角 %.1f→%.1f\n", s0.reliefCamera.distance, s1.reliefCamera.distance,
                        s0.reliefCamera.fov, s1.reliefCamera.fov);
            check(s1.reliefCamera.distance < s0.reliefCamera.distance * 0.6 && s1.reliefCamera.fov > s0.reliefCamera.fov + 10 &&
                  s1.reliefCamera.yaw == s0.reliefCamera.yaw && s1.region.scale == s0.region.scale && s1.region.cx == s0.region.cx,
                  "高低差：スライダで距離と視野角だけが変わる");
            wait(1500);
            view->grab().save("camera2.png");
            tapC(camButton);
            check(!camPanel->isVisible(), "もう一度押すとしまう");
            pane->applySnapshot(s0);
            wait(2500);
        }
        fsx::Snapshot s = pane->snapshot();
        check(s.mode == fsx::Mode::Relief && !view->image().isNull(), "高低差に切り替わる");
        QImage r0 = view->grab().toImage();
        r0.save("relief.png");
        drag(view, QPoint(120, 400), QPoint(220, 430));
        fsx::Snapshot q = pane->snapshot();
        check(std::fabs((s.reliefCamera.yaw - q.reliefCamera.yaw) - 100 * 0.008) < 0.08 && q.region.scale == s.region.scale && q.region.cx == s.region.cx,
              "高低差：1 本指で向きだけが変わる");
        wait(1500);
        // つまむ：指の間にあった地形の点が、離した所に来る
        const fsx::Snapshot before = pane->snapshot();
        // 触れた点の高さは外からは分からないので、どれかの高さの水平面で「同じ点が指に付いてきた」ことを確かめる
        auto ground = [&](const fsx::Snapshot &sn, QPoint p, double h, double &x, double &y) {
            fsx::Vec3 e = sn.reliefCamera.position(), d = sn.reliefCamera.rayDirection(double(p.x()) / view->width(), double(p.y()) / view->height(), double(view->width()) / view->height());
            fsx::Vec3 g = e + d * ((h - e.y) / d.y);
            const double A = double(view->width()) / view->height();
            x = sn.region.cxDouble() + ((g.x / A + 1) / 2 - 0.5) * sn.region.scale;
            y = sn.region.cyDouble() + (0.5 - (g.z + 1) / 2) * sn.region.scale / A;
        };
        double x0, y0, x1, y1;
        const QPoint m(200, 470);
        pinch(view, m + QPoint(-30, 0), m + QPoint(30, 0), m + QPoint(-90, 0), m + QPoint(90, 0));
        const fsx::Snapshot after = pane->snapshot();
        double off = 1e9;
        for (int i = 0; i <= 200; i++) {
            const double h = before.relief.heightScale * i / 200;
            ground(before, m, h, x0, y0);
            ground(after, m, h, x1, y1);
            off = std::min(off, std::hypot(x1 - x0, y1 - y0) / after.region.scale);
        }
        std::printf("      範囲 %.3f→%.3f  指の下の点のずれ：範囲の %.2f%%\n", before.region.scale, after.region.scale, 100 * off);
        check(std::fabs(before.region.scale / after.region.scale - 3) < 0.1 && same(before.reliefCamera, after.reliefCamera) &&
              off < 0.02, "高低差：つまむと、向きはそのままで範囲が狭まる");
        wait(3000);
        view->grab().save("relief2.png");
        tap(view, QPoint(200, 420), 600);
        check(!pane->snapshot().settings.julia, "高低差：長押しはジュリア集合にならない（回転の中心になる）");

        mode->setCurrentIndex(2);
        wait(6000);
        s = pane->snapshot();
        view->grab().save("space.png");
        check(s.mode == fsx::Mode::Space, "立体に切り替わる");
        {
            tapC(camButton);
            slide(camDist, place(camDist), place(camDist) - 0.25);
            const fsx::Snapshot s1 = pane->snapshot();
            std::printf("      距離 %.3f→%.4f\n", s.camera.distance, s1.camera.distance);
            check(s1.camera.distance < s.camera.distance * 0.2 && std::fabs(s1.camera.yaw - s.camera.yaw) < 1e-9, "立体：スライダで近づく");
            wait(3000);
            // 物の中に入ると真っ黒になる
            QImage in = view->image().convertToFormat(QImage::Format_RGB32).scaled(64, 64);
            double sum = 0;
            for (int y = 0; y < 64; y++) for (int x = 0; x < 64; x++) sum += qGray(in.pixel(x, y));
            std::printf("      明るさの平均 %.1f\n", sum / 4096);
            check(sum / 4096 > 12, "立体：近づいても物の中に入らない");
            view->grab().save("camera3.png");
            tapC(camButton);
            pane->applySnapshot(s);
            wait(3000);
            s = pane->snapshot();
        }
        drag(view, QPoint(120, 400), QPoint(200, 440));
        q = pane->snapshot();
        check(std::fabs((s.camera.yaw - q.camera.yaw) - 80 * 0.008) < 0.08 && std::fabs(q.camera.pitch - s.camera.pitch - 40 * 0.008) < 0.08 &&
              q.camera.distance == s.camera.distance, "立体：1 本指で向きだけが変わる");
        wait(5000);
        s = pane->snapshot();
        pinch(view, QPoint(170, 400), QPoint(230, 400), QPoint(110, 400), QPoint(290, 400));
        q = pane->snapshot();
        std::printf("      距離 %.3f→%.3f\n", s.camera.distance, q.camera.distance);
        check(std::fabs(s.camera.distance / q.camera.distance - 3) < 0.15 && s.camera.yaw == q.camera.yaw, "立体：つまむと近づく");
        wait(5000);
        s = pane->snapshot();
        pinch(view, QPoint(170, 400), QPoint(230, 400), QPoint(210, 460), QPoint(270, 460));
        q = pane->snapshot();
        check(s.camera.yaw == q.camera.yaw && (q.camera.target() - s.camera.target()).length() > 0.01, "立体：2 本指でなぞると平行に動く");
        wait(4000);
        s = pane->snapshot();
        tap(view, QPoint(200, 400), 600);
        q = pane->snapshot();
        check((q.camera.position() - s.camera.position()).length() < 1e-6 && !same(s.camera, q.camera), "立体：長押しした点が回転の中心になる");
        wait(3000);

        mode->setCurrentIndex(3);
        wait(2500);
        QImage b0 = view->image();
        wait(1500);
        check(pane->snapshot().mode == fsx::Mode::Buddha && b0 != view->image(), "ブッダブロ：絵が少しずつ細かくなる");
        view->grab().save("buddha.png");
        s = pane->snapshot();
        drag(view, QPoint(200, 300), QPoint(250, 350));
        check(pane->snapshot().region.cx != s.region.cx, "ブッダブロ：1 本指で移動");

        // 設定の引き出しに収まるか（いちばん長い欄まで）
        mode->setCurrentIndex(0);
        for (int i = 0; i < 4; i++) {
            mode->setCurrentIndex(i);
            drawer->setOpen(true);
            wait(300);
            auto *ar = pane->findChild<QScrollArea *>();
            std::printf("      表示方式 %d 設定の幅 %d / 引き出し %d  横にはみ出し %d\n", i, ar->widget()->width(), ar->viewport()->width(), ar->horizontalScrollBar()->maximum());
            check(ar->horizontalScrollBar()->maximum() == 0, "設定が引き出しの幅に収まる");
        }
        mode->setCurrentIndex(0);
        wait(500);
    }

    // ---- 動画：キーフレームを 2 つ足して、ボタンから書き出す
    {
        auto *movie = pane->findChild<MoviePanel *>();
        auto press = [&](const char *name) {
            for (auto *b : movie->findChildren<QPushButton *>())
                if (b->text() == QString::fromUtf8(name)) { b->click(); return true; }
            return false;
        };
        pane->resetView();
        fsx::Snapshot s = pane->snapshot();
        s.anim.width = 160; s.anim.height = 90; s.anim.duration = 1; s.anim.direction = fsx::ZoomDirection::Both;
        s.settings.supersample = 1;
        pane->applySnapshot(s);
        bool ok = press("現在の表示を追加");
        tap(view, QPoint(120, 500)); tap(view, QPoint(120, 500));
        ok = press("現在の表示を追加") && ok;
        check(ok && pane->snapshot().keyframes2D.size() == 2, "キーフレームを足せる");
        QDir().mkpath("movie");
        for (const QString &f : QDir("movie").entryList(QDir::Files)) QFile::remove("movie/" + f);
        int n = 0;
        QTimer accept;
        QObject::connect(&accept, &QTimer::timeout, [&] {
            for (QWidget *t : QApplication::topLevelWidgets())
                if (auto *d = qobject_cast<QFileDialog *>(t); d && d->isVisible()) {
                    d->selectFile(QDir("movie").absoluteFilePath(QString("t%1.mp4").arg(n++)));
                    static_cast<QDialog *>(d)->done(QDialog::Accepted);
                }
        });
        accept.start(300);
        press("MP4 動画を書き出す");
        accept.stop();
        qint64 small = 1 << 30;
        const QFileInfoList made = QDir("movie").entryInfoList(QDir::Files);
        for (const QFileInfo &f : made) small = qMin(small, f.size());
        std::printf("      できたファイル %d 本  小さいほうは %lld バイト\n", int(made.size()), (long long)small);
        check(made.size() == 2 && small > 2000, "「イン・アウトを2本」で動画が 2 本できる");
        s.anim = fsx::AnimationSettings();
        s.keyframes2D.clear();
        pane->applySnapshot(s);
        QTest::qWait(500);

        // 自動生成：式・配色・拡大先が決まり、全体の表示から始まる
        check(press("自動生成"), "「自動生成」を押せる");
        const fsx::Snapshot g = pane->snapshot();
        std::printf("      %s  キーフレーム %d 個  ×%.3g  長さ %.1f 秒\n", g.settings.formula.c_str(), int(g.keyframes2D.size()),
                    g.keyframes2D.empty() ? 0 : g.baseRegion.scale / g.keyframes2D.back().scale, g.anim.duration);
        check(g.keyframes2D.size() >= 2 && g.region.scale == g.baseRegion.scale && g.baseRegion.scale / g.keyframes2D.back().scale > 50,
              "自動生成で、全体から始まる拡大の経路ができる");     // 次の核が見つからず、浅い所で止まることもある（macOS 版と同じ）
        pane->applySnapshot(s);
        QTest::qWait(500);
    }

    // ---- 途中で消しても落ちないか：計算の途中で表示方式を次々に変える
    {
        auto *mode = pane->findChild<ChoiceBox *>("modeBox");
        for (int i = 0; i < 24; i++) { mode->setCurrentIndex((i * 3 + 1) % 4); QTest::qWait(30 + (i * 37) % 200); }
        mode->setCurrentIndex(0);
        QTest::qWait(1500);
        check(pane->snapshot().mode == fsx::Mode::Plane && !view->image().isNull(), "表示方式を次々に変えても動き続ける");
    }

    // ---- ライブラリ：2 回押すと呼び戻す
    {
        auto *lib = w.findChild<LibraryPane *>();
        tabs->setCurrentIndex(2);
        QTest::qWait(50);
        lib->addItem("テスト", pane->snapshot(), view->image());
        auto *ll = lib->findChild<QListWidget *>();
        pane->resetView();
        QRect ir = ll->visualItemRect(ll->item(0));
        tap(ll->viewport(), ir.center());
        bool stay = tabs->currentIndex() == 2;
        tap(ll->viewport(), ir.center());
        QTest::qWait(100);
        check(stay && tabs->currentIndex() == 0, "ライブラリの絵を 2 回押すと呼び戻す");
        tabs->setCurrentIndex(0);
        if (!drawer->isOpen()) drawer->setOpen(true);
    }

    // ---- 幕を触ると閉じる
    QTest::qWait(200);
    tap(drawer, QPoint(drawer->width() - 12, drawer->height() - 60));
    QTest::qWait(100);
    check(!drawer->isOpen(), "絵の側を触ると引き出しが閉じる");

    // ---- 戻る
    drawer->setOpen(true);
    QTest::keyClick(&w, Qt::Key_Back);
    check(!drawer->isOpen() && w.isVisible(), "「戻る」で引き出しが閉じる");
    tabs->setCurrentIndex(2);
    QTest::keyClick(&w, Qt::Key_Back);
    check(tabs->currentIndex() == 0, "「戻る」で最初の画面へ");

    // ---- 右上のメニュー
    auto *tm = w.findChild<QToolButton *>("touchMenu");
    QMenu *menu = tm->menu();
    bool shown = false;
    QTimer::singleShot(300, [&] {
        shown = menu->isVisible();
        menu->grab().save("menu.png");
        std::printf("      メニュー %dx%d\n", menu->width(), menu->height());
        menu->close();
    });
    tapC(tm);
    QTest::qWait(500);
    check(shown, "右上のメニューを指で開ける");

    // ---- 自然物：入れ子の一覧と、手元の拡大
    tabs->setCurrentIndex(1);
    auto *np = w.findChild<NaturePane *>();
    np->drawer()->setOpen(true);
    QTest::qWait(300);
    auto *nl = np->findChild<QListWidget *>();
    int r0 = nl->currentRow();
    int ls = nl->verticalScrollBar()->value();
    int os = np->findChild<QScrollArea *>()->verticalScrollBar()->value();
    drag(nl->viewport(), QPoint(100, 180), QPoint(100, 60));
    std::printf("      一覧 %d→%d 外側 %d→%d 選択 %d→%d\n", ls, nl->verticalScrollBar()->value(), os,
                np->findChild<QScrollArea *>()->verticalScrollBar()->value(), r0, nl->currentRow());
    check(nl->verticalScrollBar()->value() > ls + 60 && nl->currentRow() == r0, "種類の一覧をなぞっても選ばれず、動く");
    QTest::qWait(300);
    tap(nl->viewport(), QPoint(100, 60));
    QTest::qWait(300);
    check(nl->currentRow() != r0, "種類を指で選べる");
    np->drawer()->setOpen(false);
    auto *nv = np->findChild<ImageView *>();
    for (int i = 0; i < 40 && nv->image().isNull(); i++) QTest::qWait(250);
    QImage g0 = nv->grab().toImage();
    pinch(nv, QPoint(180, 330), QPoint(210, 330), QPoint(100, 330), QPoint(290, 330));
    QImage g1 = nv->grab().toImage();
    check(g0 != g1, "自然物の絵をつまんで拡大できる");
    g1.save("nature_zoom.png");

    // ---- 色えらび
    np->drawer()->setOpen(true);
    auto *sw = np->findChildren<ColorSwatch *>().first();
    QTimer::singleShot(400, [&] {
        for (QWidget *t : QApplication::topLevelWidgets())
            if (auto *d = dynamic_cast<SmallColorDialog *>(t)) {
                d->grab().save("color.png");
                std::printf("      色えらび %dx%d\n", d->width(), d->height());
                d->findChildren<QSlider *>().first()->setValue(120);
                d->accept();
            }
    });
    fsx::RGB col = sw->rgb();
    np->findChild<QScrollArea *>()->ensureWidgetVisible(sw, 0, 200);
    QTest::qWait(100);
    tapC(sw);
    QTest::qWait(700);
    check(toQColor(col) != toQColor(sw->rgb()), "色を選べる");

    std::printf(bad ? "\n%d 件が期待どおりではない\n" : "\nすべて期待どおり\n", bad);
    return bad ? 1 : 0;
}
