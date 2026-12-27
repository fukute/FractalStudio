#include "FractalWorker.h"

#include <QElapsedTimer>
#include <QThread>
#include <algorithm>
#include <cstdio>

#include "fsx_l10n.h"

FractalWorker::FractalWorker(QObject *parent) : QObject(parent) {}

std::string FractalWorker::mapKey(const Request &r) const {
    // 反復計算をやり直す必要がある条件をすべて並べる。
    // 色の濃さや明るさはここに入れない（計算をやり直さずに色だけ変える）
    char buf[512];
    std::string k = r.settings.formula + "|" + r.settings.z0 + "|";
    std::snprintf(buf, sizeof buf, "%d|%.17g|%.17g|%d|%.17g|%.17g|%d|%d|%d|%d|%d|%d|%d|",
                  r.settings.julia ? 1 : 0, r.settings.cRe, r.settings.cIm,
                  r.settings.convergence ? 1 : 0, r.settings.bailout, r.settings.epsilon,
                  r.settings.maxIter, r.settings.autoIter ? 1 : 0, int(r.settings.precision),
                  r.settings.supersample, r.settings.periodicity ? 1 : 0, r.width, r.height);
    k += buf;
    k += r.region.cx + "|" + r.region.cy + "|";
    std::snprintf(buf, sizeof buf, "%.17g|%.17g|", r.region.scale, r.baseScale);
    k += buf;
    for (double d : r.colors.orbitKey()) {
        std::snprintf(buf, sizeof buf, "%.17g,", d);
        k += buf;
    }
    return k;
}

void FractalWorker::runDraft(const Request &r) {
    Request d = r;
    d.width = std::max(1, r.width / 3);
    d.height = std::max(1, r.height / 3);
    d.settings.supersample = 1;

    QElapsedTimer t;
    t.start();
    const std::string key = mapKey(d);
    if (key != draftKey_ || !draft_.valid()) {
        // スライダを動かしている間は次の注文がすぐ来る。毎回打ち切ると 1 枚も出ないので、
        // 粗い絵はふつう最後まで描く。それが遅い式のときだけ打ち切れるようにする
        fsx::CancelToken *token = secDraft_ > 0.3 ? r.token.get() : nullptr;
        fsx::IterationMap m;
        if (!fsx::computeAA(*formula_, d.settings, d.region, d.baseScale, d.width, d.height, token, &d.colors, m)) return;
        draft_ = std::move(m);
        draftKey_ = key;
    }
    int ow = 0, oh = 0;
    std::vector<uint32_t> px = fsx::colorize(draft_, d.colors, d.lut, 0.0, ow, oh);
    secDraft_ = double(t.nsecsElapsed()) / 1e9;
    if (px.empty() || ow <= 0 || oh <= 0) return;
    QImage img(reinterpret_cast<const uchar *>(px.data()), ow, oh, ow * 4, QImage::Format_RGBX8888);
    emit produced(r.serial, img.copy(), QString::fromUtf8(fsx::T("計算中…")), draft_.method, draft_.digits);
}

void FractalWorker::run(const Request &r) {
    if (r.token && r.token->cancelled()) return;
    if (r.width <= 0 || r.height <= 0) return;

    QElapsedTimer timer;
    timer.start();

    std::string fkey = r.settings.formula + "\x1f" + r.settings.z0;
    if (!formula_ || formulaKey_ != fkey) {
        std::string err;
        fsx::CompiledFormula *f = fsx::CompiledFormula::compile(r.settings.formula, r.settings.z0, err);
        if (!f) {
            emit failed(r.serial, QString::fromUtf8(err.c_str()));
            return;
        }
        formula_.reset(f);
        formulaKey_ = fkey;
        mapKey_.clear();   // 式が変わったら作り直す
        draftKey_.clear();
    }

    std::string key = mapKey(r);
    const double samples = double(r.width) * r.height * r.settings.supersample * r.settings.supersample;
    if (r.draft && samples > 2e5) {
        // 仕上げまでにかかりそうな時間を前回から見積もり、長いときだけ粗い絵を先に出す
        const bool again = key != mapKey_ || !map_.valid();
        const double est = (again ? secPerSample_ : 0) * samples + secColorPerSample_ * samples;
        if (secPerSample_ == 0 || est > (again ? 0.25 : 0.08)) {
            runDraft(r);
            // 動かし続けている間は仕上げに入らない（次の注文が来たらそちらへ）
            for (int i = 0; i < 8; i++) {
                if (r.token && r.token->cancelled()) return;
                QThread::msleep(10);
            }
        }
    }
    bool recomputed = false;
    if (key != mapKey_ || !map_.valid()) {
        QElapsedTimer full;
        full.start();
        fsx::IterationMap m;
        if (!fsx::computeAA(*formula_, r.settings, r.region, r.baseScale,
                            r.width, r.height, r.token.get(), &r.colors, m)) {
            return;   // 打ち切られた
        }
        if (r.token && r.token->cancelled()) return;
        secPerSample_ = double(full.nsecsElapsed()) / 1e9 / samples;
        map_ = std::move(m);
        mapKey_ = key;
        recomputed = true;
    }

    int ow = 0, oh = 0;
    QElapsedTimer coloring;
    coloring.start();
    std::vector<uint32_t> px = fsx::colorize(map_, r.colors, r.lut, 0.0, ow, oh);
    secColorPerSample_ = double(coloring.nsecsElapsed()) / 1e9 / samples;
    if (r.token && r.token->cancelled()) return;
    if (px.empty() || ow <= 0 || oh <= 0) return;

    // RGBX（R,G,B,255）の並びは Qt の Format_RGBX8888 と同じ
    QImage img(reinterpret_cast<const uchar *>(px.data()), ow, oh, ow * 4, QImage::Format_RGBX8888);
    img = img.copy();   // px はこのあと消えるので複製する

    double sec = double(timer.elapsed()) / 1000.0;
    std::string status;
    if (map_.ss > 1) {
        status = fsx::TF("%d×%d  %d×%d点/画素  %.2f秒", ow, oh, map_.ss, map_.ss, sec);
    } else {
        status = fsx::TF("%d×%d  %.2f秒", ow, oh, sec);
    }
    if (!recomputed) status = fsx::TF("%d×%d  %.2f秒", ow, oh, sec);

    emit produced(r.serial, img, QString::fromUtf8(status.c_str()), map_.method, map_.digits);
}
