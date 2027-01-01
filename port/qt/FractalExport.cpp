// 数式フラクタルの画面のうち、時間のかかる仕事と保存（FractalPane の続き）
//   静止画の書き出し・動画の書き出し・所要時間の見積もり・拡大先の自動生成・ライブラリ用の状態
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>
#include <QStandardPaths>
#include <cmath>

#include "BusyDialog.h"
#include "FractalPane.h"
#include "InfoOverlay.h"
#include "KeepAwake.h"
#include "SpaceGL.h"
#include "TouchUI.h"
#include "Tr.h"
#include "VideoWriter.h"
#include "fsx_l10n.h"
#include "fsx_zoom.h"

static QString Q(const std::string &s) { return QString::fromUtf8(s.c_str()); }

static QImage toImage(const std::vector<uint32_t> &px, int w, int h) {
    return QImage(reinterpret_cast<const uchar *>(px.data()), w, h, w * 4, QImage::Format_RGBX8888).copy();
}

// ======================================================================
//  静止画
// ======================================================================
void FractalPane::saveHighRes() {
    const int w = outWidthSpin_->value(), h = outHeightSpin_->value();
    const QString path = withSuffix(QFileDialog::getSaveFileName(this, TQ("PNG で保存"), "fractal.png", "PNG (*.png)"), "png");
    if (path.isEmpty()) return;

    // 画面側の計算を止めて、書き出しに全部の力を回す
    if (token_) token_->cancel();
    const QString text = Q(fsx::TF("高解像度で生成中… %d×%d", w, h));
    setStatus(text);

    fsx::Scene s = scene();
    s.relief.supersample = true;
    fsx::FrameOptions o;
    o.width = w;
    o.height = h;
    o.reliefCells = isTouchUI() ? 6e6 : 24e6;
    o.reliefSamples = w * h > 4500000 ? 2 : 3;      // 大きい絵は 1 画素が細かいので、2×2 点で足りる
    o.spaceAA = std::max(2, s.settings3D.antialias);
    // 画素が増えた分だけ標本も増やす（画面での目標を基準に）
    const QSize view = renderSize();
    o.buddhaSamples = (long long)(s.buddha.targetMillions * 1e6 *
                                  std::max(1.0, double(w) * h / std::max(1.0, double(view.width()) * view.height())));
    QImage out;
    QString why;
    KeepAwake awake;
    const bool done = runJob(this, text, [&](Job &job) {
        fsx::CancelToken *token = &job.token;
        token->report = [&job](double p) { job.setProgress(p); };
        try {
            fsx::FrameRenderer r(&SpaceGL::shared());
            std::vector<uint32_t> px;
            if (r.render(s, o, token, px)) out = toImage(px, w, h);
            why = Q(r.error());
        } catch (const std::bad_alloc &) {
            why = TQ("メモリが足りません。大きさや細かさを下げてください");
        }
    });
    if (!done) {
        discardEmpty(path);
        setStatus(TQ("中止しました"));
        scheduleRender();
        return;
    }
    if (out.isNull() || !writePNG(out, path)) {
        discardEmpty(path);
        setStatus(why.isEmpty() ? TQ("保存に失敗しました") : why);
        QMessageBox::warning(this, TQ("保存に失敗しました"), why.isEmpty() ? TQ("保存に失敗しました") : why);
        return;
    }
    const QString ok = Q(fsx::TF("保存しました: %s", QFileInfo(path).fileName().toUtf8().constData()));
    setStatus(ok);
    emit notice(ok);
}

// ======================================================================
//  動画
// ======================================================================
fsx::MovieJob FractalPane::movieJob(bool draft) const {
    fsx::MovieJob j;
    j.scene = scene();
    j.anim = anim_;
    j.anim.draft = draft;
    j.keys2D = keys2D_;
    j.keys3D = keys3D_;
    j.reliefCells = isTouchUI() ? 2.5e6 : 24e6;
    return j;
}

/// 何コマか描いて、書き出し全体の所要時間を見積もる。
/// 1 コマの重さは深さで大きく変わるので、浅い所・中ほど・最深部を測って平均する
void FractalPane::estimateMovie() {
    fsx::MovieJob job = movieJob(false);
    if (!job.ready()) { emit notice(TQ("キーフレームを2つ以上追加してください")); setStatus(TQ("キーフレームを2つ以上追加してください")); return; }
    if (token_) token_->cancel();
    double sum = 0;
    int n = 0;
    QString why;
    const bool done = runJob(this, TQ("所要時間を見積もっています…"), [&](Job &j) {
        try {
            fsx::MovieRenderer m(job, &SpaceGL::shared());
            std::vector<uint32_t> px;
            for (double t : {0.2, 0.6, 1.0}) {
                QElapsedTimer e;
                e.start();
                if (!m.at(t, 0, &j.token, px)) break;
                sum += double(e.nsecsElapsed()) / 1e9;
                n++;
                j.setProgress(n / 3.0);
            }
            why = Q(m.error());
        } catch (const std::bad_alloc &) {
            why = TQ("メモリが足りません。大きさや細かさを下げてください");
        }
    });
    QString text;
    if (!done) text = TQ("見積もりを中断しました");
    else if (n == 0) text = why.isEmpty() ? TQ("描けませんでした") : why;
    else {
        const double per = sum / n * job.blur();
        text = Q(fsx::TF("見積もり：全体で約 %s（%d コマ × %d 枚合成%s、1コマあたり平均 %.1f 秒）",
                         fsx::timeText(per * job.frames() * job.passes()).c_str(), job.frames(), job.blur(),
                         job.passes() > 1 ? fsx::T(" × 2本") : "", per));
    }
    setStatus(text);
    if (done) QMessageBox::information(this, TQ("所要時間を見積もる"), text);
    scheduleRender();
}

void FractalPane::exportMovie(bool draft) {
    const fsx::MovieJob job = movieJob(draft);
    if (!job.ready()) {
        const QString t = TQ("キーフレームを2つ以上追加してください");
        setStatus(t);
        QMessageBox::information(this, TQ("動画"), t);
        return;
    }
    const QString ext = VideoWriter::extension();
    const QString filter = ext == "mp4" ? "MP4 (*.mp4);;QuickTime (*.mov)" : "QuickTime (*.mov)";
    const bool pair = job.passes() > 1;

    // ---- 保存先を決める。Android は選んだ場所にしか書けないので、2 本のときは 2 回選んでもらう
    std::vector<QString> paths;
    auto ask = [&](const QString &name) { return QFileDialog::getSaveFileName(this, TQ("MP4 動画を書き出す"), name, filter); };
    if (pair && isTouchUI()) {
        for (const char *n : {"fractal_zoom-in", "fractal_zoom-out"}) {
            const QString p = ask(QString(n) + "." + ext);
            if (p.isEmpty()) {
                for (const QString &q : paths) discardEmpty(q);
                return;
            }
            paths.push_back(p);
        }
    } else {
        QString p = ask("fractal_zoom." + ext);
        if (p.isEmpty()) return;
        if (!p.contains("://") && QFileInfo(p).suffix().isEmpty()) p += "." + ext;
        if (pair) {
            const QFileInfo fi(p);
            for (const char *sfx : {"-in", "-out"})
                paths.push_back(fi.dir().filePath(fi.completeBaseName() + sfx + "." + fi.suffix()));
        } else {
            paths.push_back(p);
        }
    }
    if (token_) token_->cancel();

    const int total = job.frames(), all = total * job.passes();
    QString why, codec;
    QStringList made;
    QElapsedTimer clock;
    clock.start();
    KeepAwake awake;           // 書き出しの間、画面が消えて止まってしまわないようにする
    const bool done = runJob(this, TQ("動画を書き出し中…"), [&](Job &j) {
        try {
            fsx::MovieRenderer m(job, &SpaceGL::shared());
            std::vector<uint32_t> px;
            QElapsedTimer shown;
            for (size_t pass = 0; pass < paths.size() && !j.stopped(); pass++) {
                // 選んだ場所に直接書けないとき（Android の content://…）は、いったんアプリの中に作って写す
                const bool direct = !paths[pass].contains("://");
                const QString file = direct ? paths[pass]
                    : QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QString("/movie%1.%2").arg(pass).arg(ext);
                if (!direct) QDir().mkpath(QFileInfo(file).path());
                VideoWriter::Options o;
                o.path = file;
                o.width = job.width();
                o.height = job.height();
                o.fps = job.anim.fps;
                o.quality = job.anim.draft ? 0.5 : job.anim.quality;
                o.hevc = job.anim.hevc;
                std::unique_ptr<VideoWriter> w = VideoWriter::open(o, why);
                if (!w) { if (why.isEmpty()) why = "?"; return; }
                codec = w->codec();
                bool good = true;
                for (int i = 0; i < total && good; i++) {
                    if (!m.frame(int(pass), i, &j.token, px)) {
                        if (!j.stopped()) { why = m.error().empty() ? TQ("描けませんでした") : Q(m.error()); good = false; }
                        break;
                    }
                    if (!w->add(px.data())) { why = w->error(); good = false; }
                    if (job.anim.showPreview && (!shown.isValid() || shown.elapsed() > 250)) {
                        shown.start();
                        j.setPreview(toImage(px, o.width, o.height).scaledToWidth(std::min(640, o.width), Qt::SmoothTransformation));
                    }
                    const int n = int(pass) * total + i + 1;
                    const double sec = double(clock.elapsed()) / 1000.0;
                    QString t = pair ? Q(fsx::TF("動画 %d/%d を", int(pass) + 1, int(paths.size()))) : TQ("動画を");
                    t += Q(fsx::TF("書き出し中… %d/%d フレーム", i + 1, total));
                    if (n > 2) t += Q(fsx::TF("（残り約 %s）", fsx::timeText(sec / n * (all - n)).c_str()));
                    j.setText(t);
                    j.setProgress(double(n) / all);
                }
                if (good && !j.stopped() && !w->finish()) { why = w->error(); good = false; }
                w.reset();
                if (good && !j.stopped() && !direct && !copyFileBytes(file, paths[pass])) { why = TQ("保存に失敗しました"); good = false; }
                if (!good || j.stopped()) {
                    QFile::remove(file);            // 途中までのファイルは開けないので残さない
                    return;
                }
                if (!direct) QFile::remove(file);
                made << QFileInfo(paths[pass]).fileName();
            }
        } catch (const std::bad_alloc &) {
            why = TQ("メモリが足りません。大きさや細かさを下げてください");
        }
    });
    for (const QString &p : paths) discardEmpty(p);      // できたものは中身があるので残る
    if (!done) {
        setStatus(TQ("書き出しを中断しました"));
    } else if (!why.isEmpty()) {
        const QString t = Q(fsx::TF("書き出しエラー: %s", TQ(why).toUtf8().constData()));
        setStatus(t);
        QMessageBox::warning(this, TQ("動画"), t);
    } else {
        const QString t = Q(fsx::TF("動画を書き出しました（%s）: %s", fsx::timeText(double(clock.elapsed()) / 1000.0).c_str(),
                                    (made.join(" / ") + " / " + codec).toUtf8().constData()));
        setStatus(t);
        emit notice(t);
    }
    scheduleRender();
}

// ======================================================================
//  拡大先の自動生成
// ======================================================================
void FractalPane::autoGenerate(bool thenExport) {
    if (mode_ == fsx::Mode::Space) return;
    if (token_) token_->cancel();
    fsx::AutoZoomResult r;
    const bool done = runJob(this, TQ("拡大先を探しています…"), [&](Job &j) {
        r = fsx::autoZoom(settings_, colors_, gradient_, baseRegion_, anim_.width, anim_.height, autoZoom_, &j.token,
                          [&j](double p, const std::string &s) { j.setProgress(p); j.setText(Q(s)); });
    });
    if (!done || !r.ok) {
        const QString t = done ? Q(r.message) : TQ("自動生成を中断しました");
        setStatus(t);
        if (done) QMessageBox::information(this, TQ("自動生成"), t);
        scheduleRender();
        return;
    }
    settings_ = r.settings;
    colors_ = r.colors;
    gradient_ = r.gradient;
    gradientReversed_ = false;
    baseRegion_ = r.start;
    region_ = r.path.front();
    keys2D_ = r.path;
    anim_.colorCycle = r.colorCycle;
    if (r.duration > 0) anim_.duration = r.duration;
    history2D_.clear();
    undoButton_->setEnabled(false);
    wanted_ = serial_ + 1;
    syncUIFromState();
    updateRegionLabels();
    scheduleRender();
    // 絵ができると状態の文は上書きされるので、結果は別に知らせる
    note_ = Q(r.message);
    setStatus(note_);
    emit notice(note_);
    if (thenExport) exportMovie(false);
}

// ======================================================================
//  ライブラリ用
// ======================================================================
fsx::Snapshot FractalPane::snapshot() const {
    fsx::Snapshot s;
    s.mode = mode_;
    s.region = region_;
    s.baseRegion = baseRegion_;
    s.settings = settings_;
    s.colors = colors_;
    s.gradient = gradient_;
    s.relief = relief_;
    s.reliefCamera = reliefCamera_;
    s.settings3D = settings3D_;
    s.camera = camera_;
    s.buddha = buddha_;
    s.anim = anim_;
    s.keyframes2D = keys2D_;
    return s;
}

void FractalPane::applySnapshot(const fsx::Snapshot &s) {
    if (s.isNature()) return;
    mode_ = s.mode;
    region_ = s.region;
    baseRegion_ = s.baseRegion;
    settings_ = s.settings;
    colors_ = s.colors;
    gradient_ = s.gradient;
    gradientReversed_ = false;
    relief_ = s.relief;
    reliefCamera_ = s.reliefCamera;
    settings3D_ = s.settings3D;
    camera_ = s.camera;
    buddha_ = s.buddha;
    anim_ = s.anim;
    keys2D_ = s.keyframes2D;
    history2D_.clear();
    history3D_.clear();
    interacting_ = false;
    wanted_ = serial_ + 1;
    syncUIFromState();
    updateModeUI();
    updateRegionLabels();
    scheduleRender();
}
