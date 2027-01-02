// 端末の部品（GPU・動画の変換器）が本当に使えるかを確かめる処理
//
//   ・パソコンでは fsx_space / fsx_movie から呼ぶ
//   ・Android では -DFSX_SELFTEST=ON で作ったアプリが、起動のあとに自分で走らせてログに出す
//     （.github/workflows/check.yml。配布するアプリには入らない）
#pragma once
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QPushButton>
#include <QApplication>
#include <QDialog>
#include <QStandardPaths>
#include <QString>
#include <QTabWidget>
#include <QThread>
#include <QTimer>
#include <cmath>
#include <cstdio>

#include "FractalPane.h"
#include "LibraryPane.h"
#include "LibraryShare.h"
#include "SpaceGL.h"
#include "VideoWriter.h"
#include "glprobe.h"
#include "fsx_scene.h"

namespace selftest {

inline void say(const QString &s) {
    qWarning("SELFTEST %s", qUtf8Printable(s));
}

/// 立体 5 種類を GPU と CPU の両方で描いて比べる。食い違った数を返す（GPU が使えないときは -1）
inline int space(int w, int h, const QString &folder = QString()) {
    SpaceGL &gl = SpaceGL::shared();
    const std::vector<float> grad = fsx::spaceGradient(fsx::GradientPalette::presets()[0]);
    int bad = 0;
    bool any = false;
    for (int k = 0; k < 5; k++) {
        fsx::Settings3D s;
        s.type = fsx::SpaceType(k);
        s.maxIter = fsx::spaceDefaultIter(s.type);
        const fsx::SpaceParams p = fsx::makeSpaceParams(s, fsx::spaceDefaultCamera(s.type), w, h, 1);
        fsx::SpaceImage a, b;
        QElapsedTimer t;
        t.start();
        gl.render(p, grad, nullptr, a);
        const double tg = double(t.nsecsElapsed()) / 1e6;
        const bool gpu = QString::fromUtf8(gl.methodName()).startsWith("GPU");
        any = any || gpu;
        t.start();
        fsx::renderSpaceCPU(p, grad, nullptr, b);
        const double tc = double(t.nsecsElapsed()) / 1e6;
        double sum = 0, off = 0;
        for (size_t i = 0; i < a.px.size(); i++) {
            for (int c = 0; c < 24; c += 8) sum += std::abs(int((a.px[i] >> c) & 255) - int((b.px[i] >> c) & 255));
            const bool ha = a.depth[i] > 0, hb = b.depth[i] > 0;
            if (ha != hb || (ha && std::fabs(a.depth[i] - b.depth[i]) > 0.02f * b.depth[i])) off++;
        }
        const double diff = sum / 3 / double(a.px.size()), far = 100 * off / double(a.px.size());
        say(QString("space %1 %2 %3 ms / CPU %4 ms  color %5/255  depth %6%").arg(k).arg(gpu ? "GPU" : "(CPU)")
                .arg(tg, 0, 'f', 0).arg(tc, 0, 'f', 0).arg(diff, 0, 'f', 2).arg(far, 0, 'f', 2));
        if (diff > 3 || far > 2) bad++;
        if (!folder.isEmpty())
            QImage(reinterpret_cast<const uchar *>(a.px.data()), w, h, w * 4, QImage::Format_RGBX8888).save(QString("%1/space%2.png").arg(folder).arg(k));
    }
    say("device " + gl.deviceName() + " " + gl.failure());
    return any ? bad : -1;
}

/// 短い動画を 1 本書き出す。だめなら false
inline bool movie(const QString &path, int mode, int w, int h, double sec, bool hevc) {
    fsx::MovieJob j;
    j.scene.mode = fsx::Mode(mode);
    j.scene.gradient = fsx::GradientPalette::presets()[0];
    j.anim.width = w;
    j.anim.height = h;
    j.anim.duration = sec;
    j.scene.buddha.animMillions = 0.5;
    j.keys2D = {fsx::Region2D(-0.7436, 0.1318, 3.6), fsx::Region2D(-0.7436, 0.1318, 0.05)};
    fsx::Camera3D a = fsx::spaceDefaultCamera(fsx::SpaceType::Mandelbulb), b = a;
    b.yaw += 1.2;
    b.distance = 2.0;
    j.keys3D = {a, b};

    fsx::MovieRenderer m(j, &SpaceGL::shared());
    VideoWriter::Options o;
    o.path = path;
    o.width = j.width();
    o.height = j.height();
    o.fps = j.anim.fps;
    o.hevc = hevc;
    QString err;
    std::unique_ptr<VideoWriter> v = VideoWriter::open(o, err);
    if (!v) { say("movie NG open: " + err); return false; }
    std::vector<uint32_t> px;
    for (int i = 0; i < j.frames(); i++)
        if (!m.frame(0, i, nullptr, px) || !v->add(px.data())) { say(QString("movie NG frame %1: %2").arg(i).arg(v->error())); return false; }
    if (!v->finish()) { say("movie NG finish: " + v->error()); return false; }
    say(QString("movie ok %1 %2x%3 %4 frames %5 bytes").arg(v->codec()).arg(o.width).arg(o.height).arg(j.frames()).arg(QFileInfo(path).size()));
    return true;
}

/// お気に入りの共有：本物の画面から共有ファイルを作る。場所を選ぶ画面は外から操作する
inline void share(QWidget *window) {
    auto *lib = window->findChild<LibraryPane *>();
    auto *pane = window->findChild<FractalPane *>();
    window->findChild<QTabWidget *>()->setCurrentIndex(2);
    lib->addItem("Android から", pane->snapshot(), pane->currentImage());
    QTimer::singleShot(800, window, [] {
        QWidget *d = QApplication::activeModalWidget();
        if (auto *b = d ? d->findChild<QPushButton *>("shareCreate") : nullptr) b->click();
    });
    auto *t = new QTimer(window);
    QObject::connect(t, &QTimer::timeout, window, [lib, t] {
        LibraryShare *s = lib->share();
        if (!s->isOn() || s->isBusy()) return;
        t->deleteLater();
        say("share on " + s->place() + " 問題[" + s->problem() + "]");
        // 絵に撮れるように、少し出したままにしてから閉じる
        QTimer::singleShot(8000, lib, [] { if (auto *d = qobject_cast<QDialog *>(QApplication::activeModalWidget())) d->accept(); });
    });
    t->start(500);
    lib->findChild<QPushButton *>("libraryShare")->click();
}

/// 前に共有を始めてあれば、起動し直したあとも読み書きできるか
inline void shareAgain(QWidget *window) {
    auto *lib = window->findChild<LibraryPane *>();
    if (!lib->share()->isOn()) return;
    lib->addItem("起動し直したあと", window->findChild<FractalPane *>()->snapshot(), QImage());
    QTimer::singleShot(5000, lib, [lib] {
        LibraryShare *s = lib->share();
        say(QString("share again %1 問題[%2] %3 件 %4").arg(s->place(), s->problem()).arg(lib->store().items().size())
                .arg(s->lastSync().isValid() ? "ok" : "まだ合っていない"));
    });
}

/// 合図（cache/go に書かれた言葉）を待って、本物の保存ボタンを押す。保存画面は外（emulator.sh）から操作する
inline void waitForSave(QWidget *window) {
    auto *t = new QTimer(window);
    QObject::connect(t, &QTimer::timeout, window, [window, t] {
        const QString go = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/go";
        QFile f(go);
        if (!f.open(QIODevice::ReadOnly)) return;
        const QString what = QString::fromUtf8(f.readAll()).trimmed();
        f.close();
        f.remove();
        t->stop();
        if (what == "share") {
            say("save begin share");
            share(window);
            say("save end share");
            t->start(500);
            return;
        }
        auto *tabs = window->findChild<QTabWidget *>();
        const int page = what == "nature" ? 1 : what == "library" ? 2 : 0;
        tabs->setCurrentIndex(page);
        if (what == "movie") {
            auto *pane = window->findChild<FractalPane *>();
            fsx::Snapshot s = pane->snapshot();
            s.mode = fsx::Mode::Plane;
            s.keyframes2D = {fsx::Region2D(-0.7436, 0.1318, 3.6), fsx::Region2D(-0.7436, 0.1318, 0.5)};
            s.anim.width = 320;
            s.anim.height = 240;
            s.anim.duration = 1;
            s.anim.direction = fsx::ZoomDirection::Both;
            pane->applySnapshot(s);
        }
        const QString text = what == "movie" ? "MP4 動画を書き出す" : what == "library" ? "書き出す" : "PNG で保存";
        QPushButton *hit = nullptr;
        for (QPushButton *b : tabs->widget(page)->findChildren<QPushButton *>())
            if (!hit && b->text() == text) hit = b;
        say("save begin " + what + (hit ? "" : " ボタンが無い"));
        if (hit) hit->click();
        say("save end " + what);
        t->start(500);
    });
    t->start(500);
}

/// アプリの中で走らせる（Android の確認用）。部品を試してから、表示方式を順に切り替えて見せる
inline void runInApp(QWidget *window) {
    auto *pane = window->findChild<FractalPane *>();
    waitForSave(window);
    QTimer::singleShot(2000, window, [window] { shareAgain(window); });
    SpaceGL::shared().setForced(true);       // エミュレータの GPU（SwiftShader）でも試す
    QTimer::singleShot(6000, window, [pane] {
        glprobe::run();
        QThread *t = QThread::create([] {
            const int bad = space(160, 120);
            say(QString("space result %1").arg(bad));
            const QString dir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
            QDir().mkpath(dir);
            for (int i = 0; i < 4; i++) movie(dir + QString("/t%1.mp4").arg(i), i, 640, 360, 1, false);
            movie(dir + "/tall.mp4", 0, 1080, 1920, 0.5, false);
            movie(dir + "/hevc.mp4", 0, 640, 360, 1, true);
        });
        QObject::connect(t, &QThread::finished, pane, [pane, t] {
            t->deleteLater();
            for (int i = 1; i <= 4; i++)
                QTimer::singleShot((i - 1) * 30000, pane, [pane, i] {
                    fsx::Snapshot s = pane->snapshot();
                    s.mode = fsx::Mode(i % 4);
                    if (i == 1) fsx::applyReliefStyle(0, s.relief, s.reliefCamera, s.colors, s.gradient);
                    pane->applySnapshot(s);
                    say(QString("mode %1").arg(i % 4));
                });
        });
        t->start();
    });
}

}  // namespace selftest
