// マウスの操作の確認（囲んで拡大・移動・縮小・取り消し）
//     QT_QPA_PLATFORM=offscreen ./fsx_mouse [囲んでいる途中の絵.png]
#include <QApplication>
#include <QComboBox>
#include <QFile>
#include <QSlider>
#include <QToolButton>
#include <QtTest/QtTest>
#include <cmath>
#include <cstdio>

#include "FractalPane.h"
#include "ImageView.h"
#include "MainWindow.h"
#include "fsx_l10n.h"
#include "fsx_nature.h"

static int bad = 0;
static void check(bool ok, const char *what) {
    std::printf("%s  %s\n", ok ? "OK " : "NG ", what);
    std::fflush(stdout);
    if (!ok) bad++;
}

static void dragTo(QWidget *v, QPoint a, QPoint b, Qt::MouseButton btn = Qt::LeftButton, Qt::KeyboardModifiers m = {}) {
    // QTest::mouseMove はボタンを押したままにできないので、自分で送る
    auto send = [&](QEvent::Type t, QPoint p, Qt::MouseButton one, Qt::MouseButtons all) {
        QMouseEvent e(t, QPointF(p), v->mapToGlobal(QPointF(p)), one, all, m);
        QApplication::sendEvent(v, &e);
    };
    send(QEvent::MouseButtonPress, a, btn, btn);
    for (int i = 1; i <= 8; i++) send(QEvent::MouseMove, a + (b - a) * i / 8, Qt::NoButton, btn);
    send(QEvent::MouseButtonRelease, b, btn, Qt::NoButton);
}

int main(int argc, char **argv) {
    Q_INIT_RESOURCE(resources);
    QApplication app(argc, argv);
    QApplication::setOrganizationName("FractalStudio");
    QApplication::setApplicationName("FractalStudioMouse");
    fsx::setLanguage(fsx::Lang::JA);
    MainWindow w;
    w.resize(1200, 760);
    w.show();
    auto *pane = w.findChild<FractalPane *>();
    auto *view = pane->findChild<ImageView *>();
    auto *mode = pane->findChild<QComboBox *>("modeBox");
    auto ready = [&](int ms) { return QTest::qWaitFor([&] { return !view->image().isNull(); }, ms); };
    check(ready(20000), "起動して絵が出る");
    QTest::qWait(1500);

    const double W = view->width(), H = view->height();
    auto region = [&] { return pane->snapshot().region; };
    struct P { double x, y; };
    auto at = [&](double px, double py) {
        const fsx::Region2D r = region();
        return P{r.cxDouble() + (px / W - 0.5) * r.scale, r.cyDouble() + (0.5 - py / H) * r.scale * H / W};
    };
    auto near = [&](P a, P b, double tol) { return std::hypot(a.x - b.x, a.y - b.y) < tol; };

    // ---- 平面：囲んで拡大。横長に囲むと、高さは表示の縦横比に合わせて伸びる
    for (int back = 0; back < 2; back++) {
        const double s0 = region().scale;
        const QPoint a(int(W * 0.3), int(H * 0.4)), b = a + QPoint(int(W * 0.25), 20);
        const double w0 = b.x() - a.x(), h0 = w0 * H / W;
        // 逆向き（右下から左上）に囲んでも、始めた点が角になる
        const P mid = back ? at(b.x() - w0 / 2, b.y() - h0 / 2) : at(a.x() + w0 / 2, a.y() + h0 / 2);
        back ? dragTo(view, b, a) : dragTo(view, a, b);
        check(std::fabs(region().scale / s0 - w0 / W) < 1e-6 && near(at(W / 2, H / 2), mid, s0 * 1e-6),
              back ? "平面：逆向きに囲んでも同じ" : "平面：囲んだ範囲が画面いっぱいになる");
        pane->undoView();
        check(std::fabs(region().scale / s0 - 1) < 1e-12, "平面：戻せる");
    }

    // ---- 移動・縮小
    {
        const double s0 = region().scale;
        const QPoint a(300, 300), b(380, 340);
        P pa = at(a.x(), a.y());
        dragTo(view, a, b, Qt::RightButton);
        check(region().scale == s0 && near(at(b.x(), b.y()), pa, s0 * 1e-6), "平面：右ドラッグで移動");
        pa = at(b.x(), b.y());
        dragTo(view, b, a, Qt::LeftButton, Qt::ControlModifier);
        check(region().scale == s0 && near(at(a.x(), a.y()), pa, s0 * 1e-6), "平面：Ctrl + ドラッグで移動");
        QTest::mouseClick(view, Qt::RightButton, {}, a);
        check(std::fabs(region().scale / s0 - 2) < 1e-9 && near(at(a.x(), a.y()), pa, s0 * 1e-6), "平面：右クリックで縮小");
        QTest::mouseDClick(view, Qt::LeftButton, {}, a);
        check(std::fabs(region().scale / s0 - 1) < 1e-9, "平面：ダブルクリックで 2 倍");
        QTest::mouseClick(view, Qt::LeftButton, Qt::ShiftModifier, a);
        check(std::fabs(region().scale / s0 - 2) < 1e-9, "平面：Shift + クリックで縮小");
        QTest::qWait(600);
        QTest::mouseClick(view, Qt::LeftButton, {}, a);
        check(std::fabs(region().scale / s0 - 2) < 1e-9, "平面：ただのクリックでは何も起きない");
    }

    // ---- esc で取り消し
    {
        const double s0 = region().scale;
        auto send = [&](QEvent::Type t, QPoint p, Qt::MouseButton one, Qt::MouseButtons all) {
            QMouseEvent e(t, QPointF(p), view->mapToGlobal(QPointF(p)), one, all, Qt::NoModifier);
            QApplication::sendEvent(view, &e);
        };
        QTest::qWait(1500);
        send(QEvent::MouseButtonPress, {250, 200}, Qt::LeftButton, Qt::LeftButton);
        send(QEvent::MouseMove, {450, 300}, Qt::NoButton, Qt::LeftButton);
        if (argc > 1) w.grab().save(argv[1]);
        QTest::keyClick(view, Qt::Key_Escape);
        send(QEvent::MouseMove, {500, 330}, Qt::NoButton, Qt::LeftButton);
        send(QEvent::MouseButtonRelease, {500, 330}, Qt::LeftButton, Qt::NoButton);
        check(region().scale == s0, "esc で囲むのを取り消せる");
    }

    // ---- 高低差：囲んで拡大（広めの 1.5 倍）、Shift で回転
    pane->resetView();
    mode->setCurrentIndex(1);
    QTest::qWait(6000);
    {
        const double s0 = region().scale;
        const fsx::Camera3D c0 = pane->snapshot().reliefCamera;
        dragTo(view, QPoint(int(W * 0.4), int(H * 0.45)), QPoint(int(W * 0.6), int(H * 0.5)));
        const double k = double(int(W * 0.6) - int(W * 0.4)) / W * 1.5;
        check(std::fabs(region().scale / s0 - k) < 1e-6 && pane->snapshot().reliefCamera == c0, "高低差：囲んだ範囲を拡大（向きはそのまま）");
        QTest::qWait(4000);
        const double s1 = region().scale;
        dragTo(view, {300, 300}, {360, 320}, Qt::LeftButton, Qt::ShiftModifier);
        check(region().scale == s1 && pane->snapshot().reliefCamera.yaw != c0.yaw, "高低差：Shift + ドラッグで回転");
    }

    // ---- ひとつ前の版の描き方と見比べる
    {
        QComboBox *look = nullptr;
        for (auto *c : pane->findChildren<QComboBox *>()) if (c->findText("Prev.Ver") >= 0) look = c;
        check(look && look->count() == 2 && look->currentIndex() == 0, "描き方は、いまの版と Prev.Ver の 2 つ");
        if (look) {
            QTest::qWait(3000);          // 回転のあとの、きれいな絵が出るのを待つ
            const QImage now = view->image();
            look->setCurrentIndex(1);
            QTest::qWait(3000);
            check(pane->snapshot().relief.previous && view->image() != now, "Prev.Ver に切り替わる");
            look->setCurrentIndex(0);
            QTest::qWait(3000);
            check(!pane->snapshot().relief.previous && view->image() == now, "いまの版に戻すと元の絵になる");
        }
    }

    // ---- 右下のアイコンで出す、カメラの距離と視野角のスライダ
    {
        auto *button = view->findChild<QToolButton *>("cameraButton");
        auto *panel = view->findChild<QWidget *>("cameraPanel");
        auto *dist = view->findChild<QSlider *>("cameraDistance"), *fov = view->findChild<QSlider *>("cameraFov");
        if (!panel->isVisible()) QTest::mouseClick(button, Qt::LeftButton);
        check(panel->isVisible(), "アイコンでカメラのスライダが出る");
        const fsx::Snapshot s0 = pane->snapshot();
        dist->setSliderDown(true);
        for (int i = 0; i < 20; i++) { dist->setValue(dist->value() + 5); QTest::qWait(10); }
        dist->setSliderDown(false);
        fov->setValue(fov->value() - 100);
        const fsx::Snapshot s1 = pane->snapshot();
        check(s1.reliefCamera.distance > s0.reliefCamera.distance * 1.3 && s1.reliefCamera.fov < s0.reliefCamera.fov - 5 &&
              s1.region.scale == s0.region.scale, "スライダで距離と視野角が変わる");
        QTest::mouseClick(panel, Qt::LeftButton, Qt::ShiftModifier, QPoint(3, 3));
        check(region().scale == s0.region.scale, "スライダの板を押しても絵は動かない");
        QTest::qWait(1000);
        if (argc > 2) w.grab().save(argv[2]);
        QTest::mouseClick(button, Qt::LeftButton);
        check(!panel->isVisible(), "もう一度押すとしまう");
        pane->applySnapshot(s0);
        QTest::qWait(1500);
    }

    // ---- 立体：ドラッグで回転、Shift で囲んで近づく
    mode->setCurrentIndex(2);
    QTest::qWait(8000);
    {
        const fsx::Camera3D c0 = pane->snapshot().camera;
        dragTo(view, {300, 300}, {360, 320});
        const fsx::Camera3D c1 = pane->snapshot().camera;
        check(c1.yaw != c0.yaw && c1.distance == c0.distance, "立体：ドラッグで回転");
        QTest::qWait(5000);
        dragTo(view, QPoint(int(W * 0.4), int(H * 0.4)), QPoint(int(W * 0.6), int(H * 0.6)), Qt::LeftButton, Qt::ShiftModifier);
        const fsx::Camera3D c2 = pane->snapshot().camera;
        std::printf("      距離 %.3f → %.3f\n", c1.distance, c2.distance);
        check(c2.distance < c1.distance * 0.25, "立体：Shift + ドラッグで囲んだ所へ近づく");
    }

    // ---- ブッダブロ：グラデーションを選ぶと、そのまま色が変わる（3 層でも単層でも）
    mode->setCurrentIndex(3);
    QTest::qWait(3000);
    {
        auto *grad = pane->findChild<QComboBox *>("gradientBox");
        auto redness = [&] {
            const QImage i = view->image().scaled(48, 48);
            double r = 0, b = 0;
            for (int y = 0; y < 48; y++) for (int x = 0; x < 48; x++) { r += i.pixelColor(x, y).red(); b += i.pixelColor(x, y).blue(); }
            return r / std::max(1.0, b);
        };
        const double r0 = redness();
        check(pane->snapshot().buddha.nebula && !pane->snapshot().buddha.gradientOn(), "ブッダブロ：初めは層の色で塗る");
        grad->setCurrentIndex(1);   // 炎
        check(pane->snapshot().buddha.layerGradient, "ブッダブロ：選ぶと、グラデーションで塗る設定に切り替わる");
        const double r1 = QTest::qWaitFor([&] { return redness() > r0 * 2; }, 8000) ? redness() : redness();
        grad->setCurrentIndex(2);   // 海
        check(QTest::qWaitFor([&] { return redness() < 0.7; }, 8000), "ブッダブロ：選び直すと色が変わる");
        std::printf("      赤／青 %.2f → 炎 %.2f → 海 %.2f\n", r0, r1, redness());
        check(r1 > r0 * 2, "ブッダブロ：炎の色になる");
        fsx::Snapshot s = pane->snapshot();
        s.buddha.nebula = false;
        pane->applySnapshot(s);
        grad->setCurrentIndex(1);
        check(pane->snapshot().buddha.useGradient, "ブッダブロ：単層でも切り替わる");
        if (argc > 2) { QTest::qWait(1500); w.grab().save(argv[2]); }
    }
    std::printf(bad ? "期待どおりでないもの %d 件\n" : "すべて期待どおり\n", bad);
    return bad ? 1 : 0;
}
