#include "ModePanels.h"

#include <QCheckBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <algorithm>
#include <cmath>

#include "Controls.h"
#include "SpaceGL.h"
#include "TouchUI.h"
#include "Tr.h"

using fsx::HeightMapping;
using fsx::SpaceType;

static QString Q(const std::string &s) { return QString::fromUtf8(s.c_str()); }

// ---------------------------------------------------------------- 高低差
ReliefPanel::ReliefPanel(fsx::ReliefSettings *s, fsx::Camera3D *cam, QWidget *parent) : QGroupBox(parent) {
    trSet(this, "高低差（反復回数を高さに）");
    form_ = std::make_unique<FormBuilder>(this, new QVBoxLayout(this), [this] { emit changed(); });
    FormBuilder &f = *form_;
    f.action("おすすめのスタイルを適用", fsx::reliefStyleNames(), [this](int i) { emit styleChosen(i); });
    f.choice("描き方", fsx::reliefLookNames(), [s] { return s->previous ? 1 : 0; }, [this, s](int i) {
        fsx::setReliefClassic(*s, false);      // beta1 の描き方で保存したものも、選び直せばいまの版になる
        s->previous = i == 1;
        form_->sync();
    });
    f.check("まわりも描いて画面いっぱいにする", &s->extend);
    f.slider("高さ", 0.01, 1.5, &s->heightScale);
    f.choice("高さの対応", fsx::heightMappingNames(), [s] { return int(s->mapping); }, [s](int i) { s->mapping = HeightMapping(i); });
    f.showWhen(f.slider("立ち上がりの急さ", 0.3, 8.0, &s->steepness), [s] {
        return s->mapping == HeightMapping::Potential || s->mapping == HeightMapping::Distance || s->mapping == HeightMapping::Saturate;
    });
    f.check("高低を反転", &s->invert);
    f.slider("集合内部の高さ", 0.0, 1.0, &s->interior);

    f.heading("尖りを抑える");
    f.slider("針状の突起を消す（中央値）", 0.0, 1.0, &s->despike);
    f.slider("傾斜の上限（0=制限なし・小さいほどなだらか）", 0.0, 6.0, &s->maxSlope);
    f.slider("頂上を丸める", 0.0, 1.0, &s->topRound);
    f.slider("陰影のやわらかさ", 0.0, 1.0, &s->shadeSoftness);
    f.slider("なめらかさ（ぼかし）", 0, 8, &s->smoothing);
    f.slider("段々（段丘の数, 0=なし）", 0, 40, &s->terraces);
    f.slider("メッシュ線の本数（ワイヤーフレーム, 0=なし）", 0, 200, &s->wireframe);
    f.check("柱状にする（ビル群のような表現）", &s->columns);
    f.showWhen(f.slider("柱の太さ（セル）", 2, 32, &s->columnSize), [s] { return s->columns; });
    f.showWhen(f.slider("柱のすき間", 0.0, 0.8, &s->columnGap), [s] { return s->columns; });
    f.slider("高さで色付け", 0.0, 1.0, &s->heightTint);
    f.slider("地形の細かさ（画面の画素数に対する倍率）", 0.25, 3.0, &s->detail);

    f.heading("ライティング");
    f.slider("明るさ", 0.5, 4.0, &s->brightness);
    f.slider("環境光（日の当たらない面の明るさ）", 0.0, 2.0, &s->fill);
    f.slider("光源の方位(°)", -180.0, 180.0, &s->lightAzimuth, 0);
    f.slider("光源の高さ(°)", 3.0, 90.0, &s->lightElevation, 0);
    f.check("影", &s->shadows);
    f.slider("環境光の遮蔽(AO)", 0.0, 1.0, &s->ao);
    f.slider("つや", 0.0, 2.0, &s->specular);
    f.slider("つやの鋭さ", 4.0, 200.0, &s->shininess, 0);
    f.slider("霧", 0.0, 1.0, &s->fog);
    f.check("水面", &s->water);
    f.showWhen(f.slider("水位", 0.0, 1.0, &s->waterLevel), [s] { return s->water; });
    f.color("背景(上)", &s->bgTop);
    f.color("背景(下)", &s->bgBottom);
    f.check("アンチエイリアス", &s->supersample);
    f.slider("カメラ距離", 0.05, 10.0, &cam->distance);
    f.slider("視野角(°)", 10.0, 90.0, &cam->fov, 0);
}

// ------------------------------------------------------------------ 立体
SpacePanel::SpacePanel(fsx::Settings3D *s, fsx::Camera3D *cam, QWidget *parent) : QGroupBox(parent) {
    trSet(this, "立体フラクタル（レイマーチング）");
    gpu_ = QSettings().value("gpu3D", true).toBool();
    SpaceGL::shared().setEnabled(gpu_);
    form_ = std::make_unique<FormBuilder>(this, new QVBoxLayout(this), [this] {
        if (SpaceGL::shared().enabled() != gpu_) {
            SpaceGL::shared().setEnabled(gpu_);
            QSettings().setValue("gpu3D", gpu_);
        }
        emit changed();
    });
    FormBuilder &f = *form_;
    // 種類を変えると反復回数やカメラも合わせて変わるので、持ち主に任せる
    f.choice("種類", fsx::spaceTypeNames(), [s] { return int(s->type); }, [this, s](int i) {
        s->type = SpaceType(i);
        emit typeChosen(i);
    });
    f.showWhen(f.slider("べき指数", 2.0, 16.0, &s->power), [s] { return s->type == SpaceType::Mandelbulb; });
    f.showWhen(f.slider("スケール", -3.0, 3.0, &s->boxScale), [s] { return s->type == SpaceType::Mandelbox; });
    for (auto &q : {std::make_pair("c.x", &s->qx), std::make_pair("c.y", &s->qy),
                    std::make_pair("c.z", &s->qz), std::make_pair("c.w", &s->qw)})
        f.showWhen(f.slider(q.first, -1.5, 1.5, q.second, 3), [s] { return s->type == SpaceType::QuaternionJulia; });
    f.slider("反復回数", 1, 40, &s->maxIter);
    f.slider("最大ステップ数", 50, 1000, &s->maxSteps);
    f.slider("精度（ディテール）", 0.2, 4.0, &s->detail);
    f.slider("色の密度", 0.05, 10.0, &s->colorDensity);
    f.slider("色のずらし", 0.0, 1.0, &s->colorOffset);

    f.heading("ライティング");
    f.slider("光源の方位(°)", -180.0, 180.0, &s->lightAzimuth, 0);
    f.slider("光源の仰角(°)", -90.0, 90.0, &s->lightElevation, 0);
    f.check("光源をカメラに追従", &s->lightFollowsCamera);
    f.slider("鏡面反射", 0.0, 2.0, &s->specular);
    f.slider("アンビエントオクルージョン", 0.0, 1.0, &s->ao);
    f.check("ソフトシャドウ", &s->shadows);
    f.slider("霧", 0.0, 2.0, &s->fog);
    f.choice("アンチエイリアス", {"なし", "2×2", "3×3"}, [s] { return std::max(0, std::min(2, s->antialias - 1)); },
             [s](int i) { s->antialias = i + 1; });
    f.color("背景(上)", &s->bgTop);
    f.color("背景(下)", &s->bgBottom);

    f.heading("カメラ");
    f.slider("距離", 0.0001, 20.0, &cam->distance, 4);
    f.slider("視野角(°)", 5.0, 100.0, &cam->fov, 1);

    f.check("GPU を使う（使えないときは自動で CPU になります）", &gpu_);
    device_ = f.note("");
    trWatch(this, [this] { refreshDevice(); });
}

void SpacePanel::refreshDevice() {
    if (!device_) return;
    const QString name = SpaceGL::shared().deviceName(), why = SpaceGL::shared().failure();
    QString t = name;
    if (!why.isEmpty()) t += (t.isEmpty() ? "" : "\n") + Q(fsx::TF("CPU で描いています（%s）", TQ(why).toUtf8().constData()));
    if (device_->text() != t) device_->setText(t);
    device_->setVisible(!t.isEmpty());
}

// ------------------------------------------------------------ ブッダブロ
BuddhaPanel::BuddhaPanel(fsx::BuddhaSettings *s, QWidget *parent) : QGroupBox(parent) {
    trSet(this, "ブッダブロ（軌道の密度）");
    form_ = std::make_unique<FormBuilder>(this, new QVBoxLayout(this), [this] { emit changed(); });
    FormBuilder &f = *form_;
    f.note("発散する点 c の軌道 z₁, z₂, … が通った場所を数えて濃淡にします（Melinda Green, 1993）。上の数式・ジュリア型の設定がそのまま使われます。");
    f.action("プリセット", fsx::buddhaPresetNames(), [this, s](int i) {
        fsx::applyBuddhaPreset(i, *s);
        sync();
        emit changed();
    });
    auto three = [s] { return s->nebula; };
    auto one = [s] { return !s->nebula; };
    f.check("ネビュラブロ（反復回数の異なる3層を赤・緑・青に）", &s->nebula);
    f.showWhen(f.slider("赤の層の最大反復", 10, 50000, &s->maxR), three);
    f.showWhen(f.slider("緑の層の最大反復", 10, 50000, &s->maxG), three);
    f.showWhen(f.slider("青の層の最大反復", 10, 50000, &s->maxB), three);
    f.showWhen(f.slider("最大反復", 10, 100000, &s->maxIter), one);
    f.showWhen(f.check("グラデーションで着色", &s->useGradient), one);
    f.showWhen(f.check("3 層をグラデーションで着色", &s->layerGradient), three);
    auto layers = [s] { return s->nebula && !s->layerGradient; };
    f.showWhen(f.color("赤の層", &s->colorR), layers);
    f.showWhen(f.color("緑の層", &s->colorG), layers);
    f.showWhen(f.color("青の層", &s->colorB), layers);
    f.slider("最小反復（短い軌道を除く）", 0, 1000, &s->minIter);
    f.showWhen(f.color("色", &s->colorR), [s] { return !s->nebula && !s->useGradient; });
    f.check("アンチブッダブロ（発散しない軌道）", &s->anti);
    f.choice("標本の取り方", {"自動", "一様（全体表示向き）", "メトロポリス法（拡大向き）"}, [s] { return s->sampling; },
             [s](int i) { s->sampling = i; });
    f.slider("目標の標本数（百万）", 1.0, 2000.0, &s->targetMillions, 0);
    f.slider("解像度の倍率", 0.5, 2.0, &s->resolution);
    f.buttons({{"標本を追加（2倍に）", [this, s] {
        s->targetMillions = std::min(2000.0, s->targetMillions * 2);
        sync();
        emit changed();
    }}});
    f.heading("仕上げ");
    f.slider("明るさ", 0.1, 5.0, &s->exposure);
    f.slider("コントラスト（ガンマ）", 0.15, 1.5, &s->gamma);
    f.slider("もやを消す強さ", 0.0, 4.0, &s->blackPoint);
    f.color("背景色", &s->background);
    f.slider("動画1コマの標本数（百万）", 0.5, 200.0, &s->animMillions, 1);
}

// ------------------------------------------------------------------ 動画
MoviePanel::MoviePanel(State st, QWidget *parent) : QGroupBox(parent), st_(std::move(st)) {
    trSet(this, "連続ズーム・アニメーション");
    fsx::AnimationSettings *a = st_.anim;
    fsx::AutoZoomSettings *z = st_.zoom;
    form_ = std::make_unique<FormBuilder>(this, new QVBoxLayout(this), [this] { refreshNotes(); });
    FormBuilder &f = *form_;
    auto flat = [this] { return st_.mode() != fsx::Mode::Space; };

    // ---- 自動生成
    auto *autoBox = new QWidget(this);
    auto *av = new QVBoxLayout(autoBox);
    av->setContentsMargins(0, 0, 0, 0);
    f.add(autoBox);
    f.showWhen(autoBox, flat);
    // 自動生成の欄は箱ごと出し入れするので、別の道具で並べて一緒に更新する
    auto g = std::make_shared<FormBuilder>(autoBox, av, [this] { refreshNotes(); });
    f.onSync([g] { g->sync(); });
    auto nucleus = [z] { return z->useNucleus; };
    g->heading("自動生成");
    g->slider("拡大の深さ 10^n 倍", 2.0, 40.0, &z->depthExponent, 1);
    g->check("計算式をランダムに選ぶ", &z->randomFormula);
    g->check("配色・着色方式をランダムに選ぶ", &z->randomColor);
    g->showWhen(g->check("なめらかな面に等高線を入れる（動きが見やすい）", &z->useContours), [z] { return z->randomColor; });
    g->check("ニュートン法で核を探す（中心から放射状に開く）", &z->useNucleus);
    g->showWhen(g->slider("周期の上限", 500, 400000, &z->maxPeriod), nucleus);
    g->showWhen(g->slider("着地（ミニ集合が画面の1/n）", 3.0, 40.0, &z->landingFill, 1), nucleus);
    g->showWhen(g->slider("反復回数＝周期の何倍", 6.0, 60.0, &z->iterPerPeriod, 0), nucleus);
    g->showWhen(g->check("最後はミニマンデルブロのきわに着地", &z->minibrotLanding), [z] { return !z->useNucleus; });
    g->showWhen(g->check("中心を固定してまっすぐ寄る（試験中）", &z->centered), [z] { return !z->useNucleus; });
    g->check("深さに合う長さに動画をそろえる", &z->fitDuration);
    g->showWhen(g->slider("1秒あたりの拡大（桁）", 0.05, 0.8, &z->decadesPerSecond), [z] { return z->fitDuration; });
    g->slider("乱数の種（0 で毎回ちがう）", 0, 99999, &z->seed);
    g->slider("経路のなめらかさ（1段の拡大率）", 1.6, 6.0, &z->stepFactor);
    speed_ = g->note("");
    g->buttons({{"自動生成", [this] { emit autoGenerate(false); }},
                {"自動生成して書き出す", [this] { emit autoGenerate(true); }}});
    g->note("集合の内部に入らないように境界ぞいを追いかけて拡大先を探します。深さと画面サイズを上げるほど書き出しに時間がかかります。");

    // ---- キーフレーム
    f.heading("キーフレーム");
    list_ = new QListWidget(this);
    list_->setFixedHeight(isTouchUI() ? 130 : 96);
    enableFingerScroll(list_);
    f.add(list_);
    auto b = f.buttons({{"現在の表示を追加", [this] { emit addKey(); }},
                        {"選んだものを表示", [this] { if (list_->currentRow() >= 0) emit showKey(list_->currentRow()); }},
                        {"選んだものを削除", [this] { if (list_->currentRow() >= 0) emit removeKey(list_->currentRow()); }},
                        {"全削除", [this] { emit clearKeys(); }}});
    showBtn_ = b[1];
    removeBtn_ = b[2];
    connect(list_, &QListWidget::itemDoubleClicked, this, [this] { emit showKey(list_->currentRow()); });
    connect(list_, &QListWidget::currentRowChanged, this, [this](int i) {
        showBtn_->setEnabled(i >= 0);
        removeBtn_->setEnabled(i >= 0);
    });
    if (!isTouchUI()) f.check("範囲選択するたびにキーフレームを追加", st_.autoKey);
    f.slider("クイックズーム倍率 10^n", 1.0, 13.0, &a->quickZoomExponent, 1);
    f.buttons({{"今の表示で終わる経路にする", [this] { emit pathToCurrent(); }},
               {"現在の中心へさらに深く", [this] { emit quickZoom(); }}});

    // ---- 書き出し
    f.heading("動画");
    f.slider("動画の長さ(秒)", 1.0, 300.0, &a->duration, 1);
    f.choice("フレームレート", {"24 fps", "30 fps", "60 fps"}, [a] { return a->fps >= 60 ? 2 : a->fps >= 30 ? 1 : 0; },
             [a](int i) { a->fps = i == 2 ? 60 : i == 1 ? 30 : 24; });
    {
        auto *row = new QWidget(this);
        auto *h = new QHBoxLayout(row);
        h->setContentsMargins(0, 0, 0, 0);
        auto *lb = new QLabel(row);
        trSet(lb, "サイズ");
        h->addWidget(lb);
        auto spin = [&](int *v) {
            auto *s = new QSpinBox(row);
            s->setRange(64, 7680);
            s->setSingleStep(2);
            s->setKeyboardTracking(false);
            s->setValue(*v);
            connect(s, &QSpinBox::valueChanged, this, [this, v](int n) { *v = n; refreshNotes(); });
            f.onSync([s, v] { QSignalBlocker q(s); s->setValue(*v); });
            h->addWidget(s, 1);
        };
        spin(&a->width);
        h->addWidget(new QLabel("×", row));
        spin(&a->height);
        f.add(row);
    }
    static const std::vector<std::pair<int, int>> sizes = {{1280, 720}, {1920, 1080}, {3840, 2160}, {1080, 1080}, {1080, 1920}};
    f.action("大きさを選ぶ", {"1280×720", "1920×1080", "3840×2160", "1080×1080", "1080×1920"}, [this, a](int i) {
        a->width = sizes[size_t(i)].first;
        a->height = sizes[size_t(i)].second;
        sync();
    });
    static const std::vector<Quality> modes = {{1920, 1080, 2, 30, 2, 2}, {1920, 1080, 2, 60, 2, 2.5}, {2560, 1440, 3, 30, 2, 2.5},
                                               {3840, 2160, 2, 30, 2, 3}, {3840, 2160, 3, 60, 2, 4}, {1280, 720, 2, 30, 1, 1}};
    f.action("高精細モード", {"1080p30 ／ 2×2 ／ ブラー2　（標準の約4.5倍の時間）", "1080p60 ／ 2×2 ／ ブラー2　（約9倍）",
                              "1440p30 ／ 3×3 ／ ブラー2　（約18倍）", "4K30 ／ 2×2 ／ ブラー2　（約18倍）",
                              "4K60 ／ 3×3 ／ ブラー2　（約80倍・数日かかります）", "標準に戻す（720p30 ／ 2×2 ／ ブラー無し）"},
             [this](int i) { emit qualityChosen(modes[size_t(i)]); });
    f.choice("進み方", fsx::zoomDirectionNames(), [a] { return int(a->direction); }, [a](int i) { a->direction = fsx::ZoomDirection(i); });
    f.slider("緩急（速度の波の強さ）", 0.0, 0.9, &a->dynamics);
    f.slider("波の回数", 0, 8, &a->pulses);
    f.check("ズーム速度を一定にする", &a->constantSpeed);
    f.check("キーフレームごとに加減速", &a->easing);
    f.slider("色の回転(周/秒)", -1.0, 1.0, &a->colorCycle, 3);
    f.slider("モーションブラー（1コマの合成枚数）", 1, 8, &a->motionBlur);
    f.showWhen(f.choice("アンチエイリアス", {"なし", "2×2"}, [a] { return a->antialias3D >= 2 ? 1 : 0; }, [a](int i) { a->antialias3D = i + 1; }),
               [this] { return st_.mode() == fsx::Mode::Space; });
    f.slider("画質（ビットレート倍率）", 0.3, 4.0, &a->quality, 1);
    f.check("H.265（HEVC）で書き出す", &a->hevc);
    f.check("書き出し中にコマを画面に出す", &a->showPreview);
    path_ = f.note("");
    f.buttons({{"所要時間を見積もる", [this] { emit estimate(); }},
               {"試写（下書き画質・約8分の1の時間）", [this] { emit exportMovie(true); }},
               {"MP4 動画を書き出す", [this] { emit exportMovie(false); }}});
    trWatch(this, [this] { refreshKeys(); });
}

void MoviePanel::sync() {
    form_->sync();
    refreshKeys();
}

void MoviePanel::refreshKeys() {
    const bool space = st_.mode() == fsx::Mode::Space;
    const int keep = list_->currentRow();
    list_->clear();
    if (space) {
        for (size_t i = 0; i < st_.keys3D->size(); i++)
            list_->addItem(Q(fsx::TF("%d: 距離 %.4g", int(i) + 1, (*st_.keys3D)[i].distance)));
    } else {
        for (size_t i = 0; i < st_.keys2D->size(); i++)
            list_->addItem(QString("%1: ×%2").arg(i + 1).arg(st_.baseScale() / (*st_.keys2D)[i].scale, 0, 'g', 3));
    }
    list_->setCurrentRow(keep < list_->count() ? keep : -1);
    showBtn_->setEnabled(list_->currentRow() >= 0);
    removeBtn_->setEnabled(list_->currentRow() >= 0);
    refreshNotes();
}

void MoviePanel::refreshNotes() {
    const fsx::AnimationSettings &a = *st_.anim;
    // 1 コマあたりの拡大率（大きすぎると目で追えない）
    {
        const double frames = std::max(2.0, a.duration * a.fps) - 1;
        const double perFrame = std::pow(10, st_.zoom->depthExponent / std::max(1.0, a.direction == fsx::ZoomDirection::RoundTrip ? frames / 2 : frames));
        const double perSec = std::pow(perFrame, a.fps);
        const char *judge = perSec > 4 ? "速すぎます（長さを延ばすか深さを下げてください）"
                            : perSec > 2.2 ? "やや速めです" : perSec < 1.15 ? "ゆっくりです" : "参考動画に近い速さです";
        // 長さを自動でそろえるときは、いまの長さでの速さを出しても意味が無い
        speed_->setVisible(!st_.zoom->fitDuration);
        speed_->setText(Q(fsx::TF("1コマあたり ×%.3f（毎秒 ×%.2f）／ %s", perFrame, perSec, fsx::T(judge))));
    }
    QString t;
    bool warn = false;
    if (st_.mode() == fsx::Mode::Space) {
        t = Q(fsx::TF("キーフレーム %d 個（3D）", int(st_.keys3D->size())));
    } else if (st_.keys2D->size() < 2) {
        t = TQ("キーフレームがありません");
    } else {
        const double base = st_.baseScale();
        t = Q(fsx::TF("書き出す経路：×%.3g → ×%.3g（キーフレーム %d 個）", base / st_.keys2D->front().scale,
                      base / st_.keys2D->back().scale, int(st_.keys2D->size())));
        if (st_.pathDiffers()) {
            warn = true;
            t += "\n" + TQ("いま画面に出ている場所とは別の経路です");
        }
    }
    path_->setText(t);
    path_->setStyleSheet(warn ? "color: #d98200;" : "color: #888;");
}
