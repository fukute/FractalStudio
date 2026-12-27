// 指の操作の確認（開発用）。画面の無い環境でも動く:
//     FSX_TOUCH=1 QT_QPA_PLATFORM=offscreen ./fsx_touch
// Pixel 4 と同じ大きさ（393×805）の窓に、指の動きを送って結果を調べる。
#include <QAbstractItemView>
#include <QApplication>
#include <QCheckBox>
#include <QDir>
#include <QFile>
#include <QListWidget>
#include <QMenu>
#include <QPointingDevice>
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
    pane->findChildren<QCheckBox *>().first()->setChecked(false);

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
    for (auto *q : view->findChildren<QToolButton *>()) info = q;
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
    for (auto *q : area->findChildren<ParamSlider *>())
        if (q->isEnabled() && q->isVisible() && !ps) ps = q;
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

    auto *jb = area->findChildren<QCheckBox *>().first();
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
