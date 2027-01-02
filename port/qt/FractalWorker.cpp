#include "FractalWorker.h"

#include <QThread>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <new>

#include "SpaceGL.h"
#include "fsx_l10n.h"
#include "fsx_library.h"
#include "fsx_zoom.h"

FractalWorker::FractalWorker(QObject *parent) : QObject(parent) {
    qRegisterMetaType<RenderResult>("RenderResult");
}

static QString Q(const std::string &s) { return QString::fromUtf8(s.c_str()); }

/// 縦横比を保って、画素数が limit に収まる大きさにする
static void fit(int w, int h, double limit, int &ow, int &oh) {
    const double n = double(w) * h, k = n > limit ? std::sqrt(limit / n) : 1.0;
    ow = std::max(16, int(w * k));
    oh = std::max(16, int(h * k));
}

std::string FractalWorker::mapKey(const Request &r) {
    // 反復計算をやり直す必要がある条件をすべて並べる。
    // 色の濃さや明るさはここに入れない（計算をやり直さずに色だけ変える）
    const fsx::Settings2D &s = r.scene.settings;
    const fsx::Region2D &g = r.scene.region;
    char buf[512];
    std::string k = s.formula + "|" + s.z0 + "|";
    std::snprintf(buf, sizeof buf, "%d|%.17g|%.17g|%d|%.17g|%.17g|%d|%d|%d|%d|%d|%d|%d|",
                  s.julia ? 1 : 0, s.cRe, s.cIm, s.convergence ? 1 : 0, s.bailout, s.epsilon,
                  s.maxIter, s.autoIter ? 1 : 0, int(s.precision), s.supersample, s.periodicity ? 1 : 0, r.width, r.height);
    k += buf;
    k += g.cx + "|" + g.cy + "|";
    std::snprintf(buf, sizeof buf, "%.17g|%.17g|", g.scale, r.scene.baseScale);
    k += buf;
    for (double d : r.scene.colors.orbitKey()) {
        std::snprintf(buf, sizeof buf, "%.17g,", d);
        k += buf;
    }
    return k;
}

/// 地形を作り直す必要がある条件。光・背景・水・カメラは描くときに使うだけなので入れない
std::string FractalWorker::terrainKey(const Request &r, const std::string &map) {
    fsx::ReliefSettings t = r.scene.relief;
    const fsx::ReliefSettings d;
    t.lightAzimuth = d.lightAzimuth; t.lightElevation = d.lightElevation; t.shadows = d.shadows;
    t.specular = d.specular; t.shininess = d.shininess; t.fog = d.fog; t.supersample = d.supersample;
    t.bgTop = d.bgTop; t.bgBottom = d.bgBottom; t.water = d.water; t.waterLevel = d.waterLevel;
    t.shadeSoftness = d.shadeSoftness; t.fill = d.fill; t.brightness = d.brightness;
    fsx::Snapshot c;
    c.colors = r.scene.colors;
    // 色の設定は保存用の書き方をそのまま使う（項目が増えても数え忘れない）
    std::string k = map + (t.previous ? "prev" : "") + fsx::toJson(t).dump() + fsx::snapshotToJson(c)["colors"].dump();
    uint64_t h = 1469598103934665603ULL;
    for (uint32_t v : r.lut) h = (h ^ v) * 1099511628211ULL;
    return k + std::to_string(h);
}

bool FractalWorker::prepareFormula(const Request &r) {
    const std::string key = r.scene.settings.formula + "\x1f" + r.scene.settings.z0;
    if (formula_ && formulaKey_ == key) return true;
    std::string err;
    std::unique_ptr<fsx::CompiledFormula> f(fsx::CompiledFormula::compile(r.scene.settings.formula, r.scene.settings.z0, err));
    if (!f) {
        emit failed(r.serial, Q(err));
        return false;
    }
    buddha_.reset();       // 前の式を指しているので、先に片付ける
    buddhaKey_.clear();
    formula_ = std::move(f);
    formulaKey_ = key;
    return true;
}

void FractalWorker::emitImage(const Request &r, const std::vector<uint32_t> &px, int w, int h, const QString &status, RenderResult e) {
    if (px.empty() || w <= 0 || h <= 0) return;
    e.serial = r.serial;
    e.mode = r.scene.mode;
    e.status = status;
    // RGBX（R,G,B,255）の並びは Qt の Format_RGBX8888 と同じ。px はこのあと消えるので複製する
    e.image = QImage(reinterpret_cast<const uchar *>(px.data()), w, h, w * 4, QImage::Format_RGBX8888).copy();
    emit produced(e);
}

void FractalWorker::run(const Request &r) {
    if (r.stopped() || r.width <= 0 || r.height <= 0) return;
    timer_.start();
    try {
        if (r.scene.mode != fsx::Mode::Buddha) { buddha_.reset(); buddhaKey_.clear(); }
        if (r.scene.mode == fsx::Mode::Space) { runSpace(r); return; }
        if (!prepareFormula(r)) return;
        switch (r.scene.mode) {
        case fsx::Mode::Relief: runRelief(r); break;
        case fsx::Mode::Buddha: runBuddha(r); break;
        default: runPlane(r); break;
        }
    } catch (const std::bad_alloc &) {
        // 覚えておいたものを手放して、次の注文は受けられるようにする
        map_ = draft_ = reliefMap_ = fsx::IterationMap();
        mapKey_.clear(); draftKey_.clear(); reliefMapKey_.clear(); terrainKey_.clear();
        terrain_.reset();
        buddha_.reset();
        buddhaKey_.clear();
        emit failed(r.serial, Q(fsx::T("メモリが足りません。大きさや細かさを下げてください")));
    }
}

// ======================================================================
//  平面
// ======================================================================
void FractalWorker::runDraft(const Request &r) {
    Request d = r;
    d.width = std::max(1, r.width / 3);
    d.height = std::max(1, r.height / 3);
    d.scene.settings.supersample = 1;

    QElapsedTimer t;
    t.start();
    const std::string key = mapKey(d);
    if (key != draftKey_ || !draft_.valid()) {
        // スライダを動かしている間は次の注文がすぐ来る。毎回打ち切ると 1 枚も出ないので、
        // 粗い絵はふつう最後まで描く。それが遅い式のときだけ打ち切れるようにする
        fsx::CancelToken *token = secDraft_ > 0.3 ? r.token.get() : nullptr;
        fsx::IterationMap m;
        if (!fsx::computeAA(*formula_, d.scene.settings, d.scene.region, d.scene.baseScale, d.width, d.height, token, &d.scene.colors, m)) return;
        draft_ = std::move(m);
        draftKey_ = key;
    }
    int ow = 0, oh = 0;
    std::vector<uint32_t> px = fsx::colorize(draft_, d.scene.colors, d.lut, 0.0, ow, oh);
    secDraft_ = double(t.nsecsElapsed()) / 1e9;
    RenderResult e;
    e.method = Q(fsx::TF("%s / %d桁", fsx::T(fsx::methodName(draft_.method)), draft_.digits));
    emitImage(r, px, ow, oh, Q(fsx::T("計算中…")), e);
}

void FractalWorker::runPlane(const Request &r) {
    std::string key = mapKey(r);
    const double samples = double(r.width) * r.height * r.scene.settings.supersample * r.scene.settings.supersample;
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
        if (!fsx::computeAA(*formula_, r.scene.settings, r.scene.region, r.scene.baseScale,
                            r.width, r.height, r.token.get(), &r.scene.colors, m)) {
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
    std::vector<uint32_t> px = fsx::colorize(map_, r.scene.colors, r.lut, 0.0, ow, oh);
    secColorPerSample_ = double(coloring.nsecsElapsed()) / 1e9 / samples;
    if (r.token && r.token->cancelled()) return;
    if (px.empty() || ow <= 0 || oh <= 0) return;

    const double sec = double(timer_.elapsed()) / 1000.0;
    std::string status = map_.ss > 1 && recomputed ? fsx::TF("%d×%d  %d×%d点/画素  %.2f秒", ow, oh, map_.ss, map_.ss, sec)
                                                   : fsx::TF("%d×%d  %.2f秒", ow, oh, sec);
    RenderResult e;
    e.method = Q(fsx::TF("%s / %d桁", fsx::T(fsx::methodName(map_.method)), map_.digits));
    emitImage(r, px, ow, oh, Q(status), e);
}

// ======================================================================
//  高低差
// ======================================================================
void FractalWorker::runRelief(const Request &r) {
    const fsx::Scene &s = r.scene;
    fsx::CancelToken *token = r.token.get();
    const float tint = fsx::gradientTintRange(s.gradient);
    int gw = 0, gh = 0;
    fsx::reliefGridSize(r.width, r.height, s.relief.detail, r.reliefCells, gw, gh);
    Request grid = r;                       // 地形の点の並びで計算する（1 点 1 回）
    grid.width = gw;
    grid.height = gh;
    grid.scene.settings.supersample = 1;
    const std::string mkey = mapKey(grid), tkey = terrainKey(grid, mkey);

    // ---- 下絵：地形がまだ無ければ粗い地形を作り、小さく描いてすぐに出す
    if (!terrain_ || terrainKey_ != tkey) {
        int cw = 0, ch = 0;
        fit(gw, gh, r.quickPixels / 2.0, cw, ch);
        fsx::IterationMap m;
        if (!fsx::compute(*formula_, grid.scene.settings, s.region, s.baseScale, cw, ch, token, &s.colors, m)) return;
        std::shared_ptr<fsx::ReliefData> d = fsx::buildRelief(m, s.colors, r.lut, tint, s.relief, s.region, r.width, token);
        if (!d || !fsx::addReliefOuter(*d, *formula_, grid.scene.settings, s.baseScale, s.colors, r.lut, tint, s.relief, r.width,
                                       r.reliefCells, token)) return;
        d->coarse = true;
        terrain_ = d;
        window_.reset();
        terrainKey_ = tkey;
    }
    std::vector<uint32_t> px;
    int qw = 0, qh = 0;
    // 動かしている間は 1 枚 0.06 秒を目安に、描く大きさを決める
    double quick = r.quickPixels;
    if (r.interacting && secReliefPixel_ > 0) quick = std::max(30000.0, std::min(quick, 0.06 / secReliefPixel_));
    fit(r.width, r.height, quick, qw, qh);
    QElapsedTimer t;
    t.start();
    // 続けて動かしている間は次の注文がすぐ来る。毎回打ち切ると 1 枚も出ないので、下絵は最後まで描く
    if (fsx::renderRelief(*terrain_, s.relief, s.reliefCamera, qw, qh, nullptr, true, px, window_.get())) {
        secReliefPixel_ = double(t.nsecsElapsed()) / 1e9 / (double(qw) * qh);
        RenderResult e;
        e.relief = terrain_;
        emitImage(r, px, qw, qh, Q(fsx::T("計算中…")), e);
    }
    if (r.interacting || r.stopped()) return;

    // ---- 仕上げ：細かい地形を作って、画面の大きさで描く
    if (terrain_->coarse) {
        if (reliefMapKey_ != mkey || !reliefMap_.valid()) {
            fsx::IterationMap m;
            if (!fsx::compute(*formula_, grid.scene.settings, s.region, s.baseScale, gw, gh, token, &s.colors, m)) return;
            reliefMap_ = std::move(m);
            reliefMapKey_ = mkey;
            outerMaps_.clear();
        }
        std::shared_ptr<fsx::ReliefData> d = fsx::buildRelief(reliefMap_, s.colors, r.lut, tint, s.relief, s.region, r.width, token);
        if (!d || !fsx::addReliefOuter(*d, *formula_, grid.scene.settings, s.baseScale, s.colors, r.lut, tint, s.relief, r.width,
                                       std::min(double(r.reliefCells), 3e6), token, &outerMaps_)) return;
        terrain_ = d;
        window_.reset();
    }
    // カメラが近いときは、見えている所だけをさらに細かく計算する。その間は、いまの地形で描いた絵を見せておく
    const int need = fsx::reliefWindowNeed(*terrain_, s.relief, s.reliefCamera, r.width, r.height, r.reliefCells, window_.get());
    if (need == 0) window_.reset();
    if (need == 2) {
        if (!fsx::renderRelief(*terrain_, s.relief, s.reliefCamera, r.width, r.height, token, true, px)) return;
        RenderResult e;
        e.relief = terrain_;
        emitImage(r, px, r.width, r.height, Q(fsx::T("計算中…")), e);
        std::shared_ptr<const fsx::ReliefData> d = fsx::buildReliefWindow(*terrain_, *formula_, grid.scene.settings, s.baseScale, s.colors,
                                                                         r.lut, tint, s.relief, s.reliefCamera, r.width, r.height,
                                                                         r.reliefCells, token);
        if (r.stopped()) return;
        window_ = d;
    }
    if (!fsx::renderRelief(*terrain_, s.relief, s.reliefCamera, r.width, r.height, token, false, px, window_.get())) return;
    RenderResult e;
    e.relief = terrain_;
    e.method = Q(fsx::T(fsx::methodName(reliefMap_.method)) + fsx::TF("・地形 %d×%d", gw, gh));
    emitImage(r, px, r.width, r.height, Q(fsx::TF("%d×%d  %.2f秒", r.width, r.height, double(timer_.elapsed()) / 1000.0)), e);
}

// ======================================================================
//  立体
// ======================================================================
void FractalWorker::runSpace(const Request &r) {
    const fsx::Scene &s = r.scene;
    SpaceGL &gl = SpaceGL::shared();
    const std::vector<float> grad = fsx::spaceGradient(s.gradient);
    auto show = [&](fsx::SpaceImage &img, const QString &status) {
        auto d = std::make_shared<DepthMap>();
        d->depth = std::move(img.depth);
        d->width = img.width;
        d->height = img.height;
        d->camera = s.camera;
        RenderResult e;
        e.depth = d;
        e.method = Q(fsx::T(gl.methodName()));
        emitImage(r, img.px, img.width, img.height, status, e);
    };
    int qw = 0, qh = 0;
    double quick = std::min(double(r.quickPixels), double(r.width) * r.height / 9);
    if (secSpacePixel_ > 0) {
        // 前回の速さから、1 枚 0.05 秒（動かしていないときは 0.15 秒）に収まる大きさにする
        const double n = (r.interacting ? 0.05 : 0.15) / secSpacePixel_;
        quick = std::max(8000.0, std::min(n, r.interacting ? double(r.quickPixels) : quick));
    }
    fit(r.width, r.height, quick, qw, qh);
    fsx::SpaceImage img;
    QElapsedTimer t;
    t.start();
    if (!gl.render(fsx::makeSpaceParams(s.settings3D, s.camera, qw, qh, 1), grad, nullptr, img)) return;
    secSpacePixel_ = double(t.nsecsElapsed()) / 1e9 / (double(qw) * qh);
    show(img, Q(fsx::T("計算中…")));
    if (r.interacting || r.stopped()) return;

    if (!gl.render(fsx::makeSpaceParams(s.settings3D, s.camera, r.width, r.height, s.settings3D.antialias), grad, r.token.get(), img)) return;
    show(img, Q(fsx::TF("%d×%d  %.2f秒", r.width, r.height, double(timer_.elapsed()) / 1000.0)));
}

// ======================================================================
//  ブッダブロ
// ======================================================================
void FractalWorker::runBuddha(const Request &r) {
    const fsx::Scene &s = r.scene;
    const int w = std::max(16, int(r.width * s.buddha.resolution)), h = std::max(16, int(r.height * s.buddha.resolution));
    const std::string key = fsx::BuddhaSession::key(s.buddha, s.settings, s.region, w, h);
    const long long target = (long long)(s.buddha.targetMillions * 1e6);
    auto show = [&](double sec) {
        const double n = double(buddha_->samples()), done = std::min(1.0, n / double(std::max(1LL, target)));
        RenderResult e;
        e.method = Q(fsx::T(buddha_->methodName()));
        e.progress = done < 1 ? done : -1;
        std::string st = fsx::TF("標本 %.1f / %.0f 百万  %.1f秒", n / 1e6, double(target) / 1e6, sec);
        return std::make_pair(e, st);
    };
    if (buddha_ && buddhaKey_ == key) {
        // 色や明るさだけが変わった。蓄積はそのままで塗り直し、足りなければ続きから足す
        auto v = show(0);
        emitImage(r, buddha_->image(s.buddha, s.gradient), w, h, Q(v.second), v.first);
    } else {
        buddha_ = fsx::BuddhaSession::create(*formula_, s.buddha, s.settings, s.region, w, h, uint32_t(r.serial * 2654435761u) | 1u);
        buddhaKey_ = key;
        if (!buddha_) { buddhaKey_.clear(); return; }
    }

    const long long from = buddha_->samples();
    long long batch = 200000;
    double cost = 0;
    QElapsedTimer last;
    while (buddha_->samples() < target && !r.stopped()) {
        QElapsedTimer t;
        t.start();
        // 途中で打ち切っても標本の数は足されたことになるので、短い 1 回目は最後まで回す
        // （色のスライダを動かし続けている間に、数だけが進んでしまわないように）
        buddha_->run(std::min(batch, target - buddha_->samples()), batch > 200000 ? r.token.get() : nullptr);
        if (r.stopped()) return;
        // 1 回分が 0.3 秒ほどになるように調整する。まとめすぎると、遅い端末で絵も進み具合も動かない
        const double pace = 0.3 / std::max(1e-3, double(t.nsecsElapsed()) / 1e9);
        batch = std::min(8000000LL, std::max(50000LL, (long long)(double(batch) * std::min(2.0, pace))));

        const double sec = double(timer_.elapsed()) / 1000.0;
        auto v = show(sec);
        const double part = double(buddha_->samples() - from) / double(std::max(1LL, target - from));
        if (part < 1 && sec > 1) v.second += fsx::TF("（残り約 %s）", fsx::timeText(sec / part * (1 - part)).c_str());
        // 絵は 0.4 秒おき程度。絵づくりが重い端末では、計算の時間を食わないように間を空ける
        if (!last.isValid() || double(last.elapsed()) / 1000.0 > std::max(0.4, cost * 12) || part >= 1) {
            QElapsedTimer t1;
            t1.start();
            emitImage(r, buddha_->image(s.buddha, s.gradient), w, h, Q(v.second), v.first);
            cost = double(t1.nsecsElapsed()) / 1e9;
            last.start();
        } else {
            v.first.serial = r.serial;
            v.first.mode = s.mode;
            v.first.status = Q(v.second);
            emit produced(v.first);
        }
    }
}
