#include "FractalPane.h"

#include <QApplication>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QMessageBox>
#include <QScreen>
#include <QScrollArea>
#include <QSplitter>
#include <QVBoxLayout>
#include <cmath>
#include <cstdio>

#include "BusyDialog.h"
#include "DrawerLayout.h"
#include "FormBuilder.h"
#include "GradientBar.h"
#include "CameraOverlay.h"
#include "FavoriteButton.h"
#include "InfoOverlay.h"
#include "SpaceGL.h"
#include "TouchUI.h"
#include "Tr.h"
#include "VideoWriter.h"
#include "fsx_l10n.h"
#include "fsx_zoom.h"

static QString Q(const std::string &s) { return QString::fromUtf8(s.c_str()); }

// ======================================================================
//  作成
// ======================================================================
FractalPane::FractalPane(QWidget *parent) : QWidget(parent) {
    gradient_ = fsx::GradientPalette::presets()[0];

    view_ = new ImageView(this);
    auto *left = new QWidget(this);
    auto *lv = new QVBoxLayout(left);
    lv->setContentsMargins(0, 0, 0, 0);
    lv->setSpacing(2);
    lv->addWidget(view_, 1);

    // 座標・計算方式・状態は絵の右上に重ね、▼ で出し入れする
    info_ = new InfoOverlay(view_);
    auto *favorite = new FavoriteButton(view_, isTouchUI() ? 48 : 36);   // ▼ の左
    info_->setNeighbor(favorite);
    connect(favorite, &QToolButton::clicked, this, &FractalPane::favoriteRequested);

    // カメラの距離と視野角は、絵の右下のアイコンでいつでも出せる
    cameraUI_ = new CameraOverlay(view_);
    cameraUI_->onGrab = [this] {
        if (mode_ != fsx::Mode::Space) return;
        // 近づいても物の中に入ってしまわないように、画面中央に見えている表面を注視点にする（見え方は変わらない）
        pushHistory();
        fsx::Vec3 hit;
        if (depth_ && fsx::pickSpace(depth_->depth, depth_->width, depth_->height, depth_->camera, 0.5, 0.5, hit))
            camera_.retarget(hit);
    };
    cameraUI_->onChange = [this] { beginInteraction(); };

    // 設定は左。広い窓では並べて置き、狭い窓では絵の上に引き出す
    drawer_ = new DrawerLayout(buildPanel(), left, 380, 420, this);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(4, 4, 4, 4);
    root->addWidget(drawer_);

    SpaceGL::shared().prepare();

    // 計算は別スレッドで
    thread_ = new QThread(this);
    worker_ = new FractalWorker;
    worker_->moveToThread(thread_);
    connect(thread_, &QThread::finished, worker_, &QObject::deleteLater);
    connect(worker_, &FractalWorker::produced, this, &FractalPane::onProduced);
    connect(worker_, &FractalWorker::failed, this, &FractalPane::onFailed);
    thread_->start();

    debounce_ = new QTimer(this);
    debounce_->setSingleShot(true);
    debounce_->setInterval(120);
    connect(debounce_, &QTimer::timeout, this, [this] { pushToWorker(); });

    connect(view_, &ImageView::moved, this, &FractalPane::onMoved);
    connect(view_, &ImageView::areaSelected, this, &FractalPane::onAreaSelected);
    connect(view_, &ImageView::dragCancelled, this, [this] { setStatus(TQ("選択を取り消しました（esc）")); });
    connect(view_, &ImageView::picked, this, &FractalPane::onPicked);
    connect(view_, &ImageView::orbit, this, &FractalPane::onOrbit);
    connect(view_, &ImageView::grabbed, this, &FractalPane::onGrab);
    connect(view_, &ImageView::panned, this, &FractalPane::onPan);
    connect(view_, &ImageView::dollied, this, &FractalPane::onDolly);
    connect(view_, &ImageView::zoomedOut, this, [this] {
        // 右クリック：高低差は範囲を 2 倍に、立体は少し離れる
        pushHistory();
        if (mode_ == fsx::Mode::Space) camera_.distance *= 1.6;
        else region_.scale *= 2;
        updateRegionLabels();
        scheduleRender();
    });

    // 向きを変え終わったら、きれいに描き直す
    settle_ = new QTimer(this);
    settle_->setSingleShot(true);
    settle_->setInterval(250);
    connect(settle_, &QTimer::timeout, this, [this] {
        interacting_ = false;
        spacePanel_->sync();       // カメラの距離などの欄を、動かした後の値に合わせる
        reliefPanel_->sync();
        scheduleRender();
    });
    connect(view_, &ImageView::sizeChanged, this, [this](int, int) { scheduleRender(); });

    syncUIFromState();
    updateModeUI();
    updateRegionLabels();
    scheduleRender();
}

FractalPane::~FractalPane() {
    stop();
    thread_->quit();
    thread_->wait();   // 走ったまま消すと落ちるので、止まるまで待つ（打ち切り済みなのですぐ終わる）
    SpaceGL::shared().shutdown();
}

// ======================================================================
//  右側のパネル
// ======================================================================
QWidget *FractalPane::buildPanel() {
    auto *inner = new QWidget;
    auto *v = new QVBoxLayout(inner);
    v->setContentsMargins(6, 6, 6, 6);
    v->setSpacing(8);

    // いちばん上で表示方式を選ぶ
    modeBox_ = new ChoiceBox(inner);
    modeBox_->setObjectName("modeBox");
    modeBox_->setChoices(fsx::modeNames());
    QFont big = modeBox_->font();
    big.setBold(true);
    modeBox_->setFont(big);
    connect(modeBox_, &QComboBox::currentIndexChanged, this, [this](int i) { if (!loading_ && i >= 0) setMode(fsx::Mode(i)); });
    v->addWidget(modeBox_);

    formulaGroup_ = buildFormulaGroup();
    qualityGroup_ = buildQualityGroup();
    methodGroup_ = buildMethodGroup();
    toneGroup_ = buildToneGroup();

    reliefPanel_ = new ReliefPanel(&relief_, &reliefCamera_, inner);
    connect(reliefPanel_, &ReliefPanel::changed, this, [this] { scheduleRender(); });
    connect(reliefPanel_, &ReliefPanel::styleChosen, this, [this](int i) {
        fsx::applyReliefStyle(i, relief_, reliefCamera_, colors_, gradient_);
        gradientReversed_ = false;
        syncUIFromState();
        scheduleRender();
    });
    spacePanel_ = new SpacePanel(&settings3D_, &camera_, inner);
    connect(spacePanel_, &SpacePanel::changed, this, [this] { updateRegionLabels(); scheduleRender(); });
    connect(spacePanel_, &SpacePanel::typeChosen, this, [this](int i) {
        settings3D_.maxIter = fsx::spaceDefaultIter(fsx::SpaceType(i));
        settings3D_.colorDensity = fsx::SpaceType(i) == fsx::SpaceType::Mandelbox ? 0.5 : 2.0;
        camera_ = fsx::spaceDefaultCamera(fsx::SpaceType(i));
        spacePanel_->sync();
        updateRegionLabels();
    });
    buddhaPanel_ = new BuddhaPanel(&buddha_, inner);
    connect(buddhaPanel_, &BuddhaPanel::changed, this, [this] { scheduleRender(); });

    MoviePanel::State ms;
    ms.anim = &anim_;
    ms.zoom = &autoZoom_;
    ms.keys2D = &keys2D_;
    ms.keys3D = &keys3D_;
    ms.autoKey = &autoKey_;
    ms.mode = [this] { return mode_; };
    ms.baseScale = [this] { return baseRegion_.scale; };
    ms.pathDiffers = [this] {
        const fsx::Region2D &a = keys2D_.front();
        const double dx = fsx::bigDiff(region_.cx, a.cx), dy = fsx::bigDiff(region_.cy, a.cy);
        return std::hypot(dx, dy) > a.scale * 0.25 || std::fabs(std::log10(region_.scale / a.scale)) > 0.2;
    };
    moviePanel_ = new MoviePanel(ms, inner);
    connect(moviePanel_, &MoviePanel::addKey, this, [this] {
        if (mode_ == fsx::Mode::Space) keys3D_.push_back(camera_);
        else keys2D_.push_back(region_);
        moviePanel_->refreshKeys();
    });
    connect(moviePanel_, &MoviePanel::clearKeys, this, [this] {
        if (mode_ == fsx::Mode::Space) keys3D_.clear();
        else keys2D_.clear();
        moviePanel_->refreshKeys();
    });
    connect(moviePanel_, &MoviePanel::removeKey, this, [this](int i) {
        if (mode_ == fsx::Mode::Space) { if (i < int(keys3D_.size())) keys3D_.erase(keys3D_.begin() + i); }
        else if (i < int(keys2D_.size())) keys2D_.erase(keys2D_.begin() + i);
        moviePanel_->refreshKeys();
    });
    connect(moviePanel_, &MoviePanel::showKey, this, [this](int i) {
        pushHistory();
        if (mode_ == fsx::Mode::Space) { if (i < int(keys3D_.size())) camera_ = keys3D_[size_t(i)]; }
        else if (i < int(keys2D_.size())) region_ = keys2D_[size_t(i)];
        updateRegionLabels();
        scheduleRender();
    });
    connect(moviePanel_, &MoviePanel::pathToCurrent, this, [this] {
        // いま画面に出ている場所で終わる経路にする（全体 → いまの表示）
        if (mode_ == fsx::Mode::Space) {
            fsx::Camera3D far = camera_;
            far.distance *= 20;
            keys3D_ = {far, camera_};
            setStatus(TQ("今の視点で終わる経路にしました"));
        } else {
            fsx::Region2D wide = region_;
            wide.scale = std::max(region_.scale, baseRegion_.scale);
            keys2D_ = {wide, region_};
            setStatus(Q(fsx::TF("今の表示で終わる経路にしました（×1 → ×%.4g）", baseRegion_.scale / region_.scale)));
        }
        moviePanel_->refreshKeys();
    });
    connect(moviePanel_, &MoviePanel::quickZoom, this, [this] {
        const double f = std::pow(10, anim_.quickZoomExponent);
        if (mode_ == fsx::Mode::Space) {
            fsx::Camera3D deep = camera_;
            deep.distance /= f;
            keys3D_ = {camera_, deep};
        } else {
            fsx::Region2D deep = region_, wide = region_;
            deep.scale /= f;
            wide.scale = baseRegion_.scale;
            keys2D_ = {wide, deep};
        }
        moviePanel_->refreshKeys();
    });
    connect(moviePanel_, &MoviePanel::qualityChosen, this, [this](MoviePanel::Quality q) {
        anim_.width = q.w;
        anim_.height = q.h;
        anim_.fps = q.fps;
        anim_.motionBlur = q.blur;
        anim_.quality = q.quality;
        settings_.supersample = q.ss;
        syncUIFromState();
        setStatus(Q(fsx::TF("高精細モード：%d×%d ／ %dfps ／ %d×%d 標本 ／ ブラー %d ／ 画質 ×%.1f", q.w, q.h, q.fps, q.ss, q.ss, q.blur, q.quality)));
        if (mode_ == fsx::Mode::Plane) scheduleRender();
    });
    connect(moviePanel_, &MoviePanel::autoGenerate, this, &FractalPane::autoGenerate);
    connect(moviePanel_, &MoviePanel::estimate, this, &FractalPane::estimateMovie);
    connect(moviePanel_, &MoviePanel::exportMovie, this, &FractalPane::exportMovie);

    v->addWidget(formulaGroup_);
    v->addWidget(reliefPanel_);
    v->addWidget(spacePanel_);
    v->addWidget(buddhaPanel_);
    v->addWidget(qualityGroup_);
    v->addWidget(buildPaletteGroup());
    v->addWidget(methodGroup_);
    v->addWidget(toneGroup_);
    v->addWidget(buildSaveGroup());
    v->addWidget(moviePanel_);
    v->addStretch(1);

    auto *scroll = new QScrollArea;
    scroll->setWidget(inner);
    scroll->setWidgetResizable(true);
    // 細い画面（スマートフォンなど）では横にもずらせるようにする
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    enableFingerScroll(scroll);
    return scroll;
}

/// 並べて置くか、引き出しにするか
void FractalPane::setCompact(bool on) {
    if (drawer_) drawer_->setCompact(on);
    if (info_) info_->setCompact(on);
}

QWidget *FractalPane::buildFormulaGroup() {
    auto *box = new QGroupBox;
    trSet(box, "数式");
    auto *v = new QVBoxLayout(box);
    v->setSpacing(3);

    presetBox_ = new ChoiceBox(box);
    {
        std::vector<const char *> names;
        for (const fsx::FormulaPreset &p : fsx::formulaPresets()) names.push_back(p.name);
        presetBox_->setChoices(names);
    }
    connect(presetBox_, &QComboBox::currentIndexChanged, this, [this](int i) {
        if (!loading_) applyPreset(i);
    });
    {
        auto *row = new QHBoxLayout;
        auto *lb = new QLabel(box);
        trSet(lb, "見本");
        lb->setMinimumWidth(60);
        row->addWidget(lb);
        row->addWidget(presetBox_, 1);
        v->addLayout(row);
    }

    formulaEdit_ = new QLineEdit(box);
    formulaEdit_->setPlaceholderText("z^2 + c");
    trTip(formulaEdit_, "使える記号: z c zp i / + - * / ^ / abs fold conj re im sin cos exp log sqrt");
    connect(formulaEdit_, &QLineEdit::editingFinished, this, [this] {
        std::string s = formulaEdit_->text().toUtf8().constData();
        if (s == settings_.formula) return;
        settings_.formula = s;
        scheduleRender();
    });
    {
        auto *row = new QHBoxLayout;
        auto *lb = new QLabel(box);
        trSet(lb, "式");
        lb->setMinimumWidth(60);
        row->addWidget(lb);
        row->addWidget(formulaEdit_, 1);
        v->addLayout(row);
    }

    z0Edit_ = new QLineEdit(box);
    connect(z0Edit_, &QLineEdit::editingFinished, this, [this] {
        std::string s = z0Edit_->text().toUtf8().constData();
        if (s == settings_.z0) return;
        settings_.z0 = s;
        scheduleRender();
    });
    {
        auto *row = new QHBoxLayout;
        auto *lb = new QLabel(box);
        trSet(lb, "初期値 z₀");
        lb->setMinimumWidth(60);
        row->addWidget(lb);
        row->addWidget(z0Edit_, 1);
        v->addLayout(row);
    }

    juliaBox_ = new QCheckBox(box);
    juliaBox_->setObjectName("juliaBox");
    trSet(juliaBox_, "ジュリア集合");
    connect(juliaBox_, &QCheckBox::toggled, this, [this](bool on) {
        settings_.julia = on;
        cReSlider_->setEnabled(on);
        cImSlider_->setEnabled(on);
        if (!loading_) scheduleRender();
    });
    convergenceBox_ = new QCheckBox(box);
    trSet(convergenceBox_, "収束を判定する");
    trTip(convergenceBox_, "ニュートン法のように、発散ではなく収束で色を分ける式のとき");
    connect(convergenceBox_, &QCheckBox::toggled, this, [this](bool on) {
        settings_.convergence = on;
        if (!loading_) scheduleRender();
    });
    {
        auto *row = new QHBoxLayout;
        row->addWidget(juliaBox_);
        row->addWidget(convergenceBox_);
        row->addStretch(1);
        v->addLayout(row);
    }

    cReSlider_ = new ParamSlider("c の実部", -2, 2, settings_.cRe, 4, box);
    cImSlider_ = new ParamSlider("c の虚部", -2, 2, settings_.cIm, 4, box);
    for (ParamSlider *s : {cReSlider_, cImSlider_}) {
        connect(s, &ParamSlider::valueChanged, this, [this](double) {
            settings_.cRe = cReSlider_->value();
            settings_.cIm = cImSlider_->value();
            if (!loading_) scheduleRender();
        });
        v->addWidget(s);
    }
    return box;
}

QWidget *FractalPane::buildQualityGroup() {
    auto *box = new QGroupBox;
    trSet(box, "計算");
    auto *v = new QVBoxLayout(box);
    v->setSpacing(3);

    {
        auto *row = new QHBoxLayout;
        auto *lb = new QLabel(box);
        trSet(lb, "反復回数");
        lb->setMinimumWidth(isTouchUI() ? 70 : 132);
        row->addWidget(lb);
        maxIterSpin_ = new QSpinBox(box);
        maxIterSpin_->setRange(1, 2000000);
        maxIterSpin_->setSingleStep(50);
        maxIterSpin_->setKeyboardTracking(false);
        maxIterSpin_->setValue(settings_.maxIter);
        connect(maxIterSpin_, &QSpinBox::valueChanged, this, [this](int n) {
            settings_.maxIter = n;
            if (!loading_) scheduleRender();
        });
        row->addWidget(maxIterSpin_, 1);
        autoIterBox_ = new QCheckBox(box);
        trSet(autoIterBox_, "自動");
        trTip(autoIterBox_, "拡大するほど反復回数を増やします");
        connect(autoIterBox_, &QCheckBox::toggled, this, [this](bool on) {
            settings_.autoIter = on;
            if (!loading_) scheduleRender();
        });
        row->addWidget(autoIterBox_);
        v->addLayout(row);
    }

    precisionBox_ = new ChoiceBox(box);
    precisionBox_->setChoices({fsx::precisionName(fsx::Precision::Auto),
                               fsx::precisionName(fsx::Precision::Double),
                               fsx::precisionName(fsx::Precision::DoubleDouble),
                               fsx::precisionName(fsx::Precision::Perturbation)});
    connect(precisionBox_, &QComboBox::currentIndexChanged, this, [this](int i) {
        settings_.precision = fsx::Precision(i);
        if (!loading_) scheduleRender();
    });
    {
        auto *row = new QHBoxLayout;
        auto *lb = new QLabel(box);
        trSet(lb, "精度");
        lb->setMinimumWidth(60);
        row->addWidget(lb);
        row->addWidget(precisionBox_, 1);
        v->addLayout(row);
    }

    ssBox_ = new ChoiceBox(box);
    ssBox_->setChoices({"1×1（速い）", "2×2", "3×3", "4×4（きれい）"});
    connect(ssBox_, &QComboBox::currentIndexChanged, this, [this](int i) {
        settings_.supersample = i + 1;
        if (!loading_) scheduleRender();
    });
    {
        auto *row = new QHBoxLayout;
        auto *lb = new QLabel(box);
        trSet(lb, "なめらかさ");
        lb->setMinimumWidth(60);
        row->addWidget(lb);
        row->addWidget(ssBox_, 1);
        v->addLayout(row);
    }

    bailoutSlider_ = new ParamSlider("脱出半径", 2, 10000, settings_.bailout, 0, box);
    connect(bailoutSlider_, &ParamSlider::valueChanged, this, [this](double d) {
        settings_.bailout = d;
        if (!loading_) scheduleRender();
    });
    v->addWidget(bailoutSlider_);

    periodicityBox_ = new QCheckBox(box);
    trSet(periodicityBox_, "周期で打ち切る（速くなる）");
    connect(periodicityBox_, &QCheckBox::toggled, this, [this](bool on) {
        settings_.periodicity = on;
        if (!loading_) scheduleRender();
    });
    v->addWidget(periodicityBox_);
    return box;
}

QWidget *FractalPane::buildSaveGroup() {
    auto *box = new QGroupBox;
    trSet(box, "表示と静止画の保存");
    auto *v = new QVBoxLayout(box);
    v->setSpacing(3);
    {
        auto *row = new QHBoxLayout;
        auto *lb = new QLabel(box);
        trSet(lb, "書き出しの大きさ");
        lb->setWordWrap(isTouchUI());
        row->addWidget(lb);
        outWidthSpin_ = new QSpinBox(box);
        outWidthSpin_->setRange(64, 20000);
        outWidthSpin_->setValue(2560);
        outWidthSpin_->setSingleStep(160);
        outHeightSpin_ = new QSpinBox(box);
        outHeightSpin_->setRange(64, 20000);
        outHeightSpin_->setValue(1600);
        outHeightSpin_->setSingleStep(160);
        if (isTouchUI()) {
            // 初めは画面の大きさ（そのまま壁紙にできる）
            if (QScreen *sc = QGuiApplication::primaryScreen()) {
                QSizeF px = QSizeF(sc->size()) * sc->devicePixelRatio();
                outWidthSpin_->setValue(int(std::lround(px.width())));
                outHeightSpin_->setValue(int(std::lround(px.height())));
            }
        }
        row->addWidget(outWidthSpin_, 1);
        row->addWidget(new QLabel("×", box));
        row->addWidget(outHeightSpin_, 1);
        v->addLayout(row);

        auto *row2 = new QHBoxLayout;
        auto *save = new QPushButton(box);
        trSet(save, "PNG で保存");
        connect(save, &QPushButton::clicked, this, &FractalPane::saveHighRes);
        auto *reset = new QPushButton(box);
        trSet(reset, "表示を戻す");
        connect(reset, &QPushButton::clicked, this, &FractalPane::resetView);
        undoButton_ = new QPushButton(box);
        trSet(undoButton_, "一つ前に戻る");
        undoButton_->setEnabled(false);
        connect(undoButton_, &QPushButton::clicked, this, &FractalPane::undoView);
        row2->addWidget(save);
        row2->addStretch(1);
        v->addLayout(row2);
        auto *row3 = new QHBoxLayout;
        row3->addWidget(reset);
        row3->addWidget(undoButton_);
        row3->addStretch(1);
        v->addLayout(row3);
    }
    return box;
}

QWidget *FractalPane::buildPaletteGroup() {
    auto *box = new QGroupBox;
    trSet(box, "配色");
    auto *v = new QVBoxLayout(box);
    v->setSpacing(3);

    gradientBox_ = new ChoiceBox(box);
    gradientBox_->setObjectName("gradientBox");
    {
        std::vector<const char *> names;
        for (const fsx::GradientPalette &p : fsx::GradientPalette::presets()) names.push_back(p.name.c_str());
        gradientBox_->setChoices(names);
    }
    connect(gradientBox_, &QComboBox::currentIndexChanged, this, [this](int i) {
        if (!loading_) applyGradient(i);
    });
    v->addWidget(gradientBox_);

    gradBar_ = new GradientBar(box);
    gradBar_->setPalette(gradient_);
    v->addWidget(gradBar_);

    {
        auto *row = new QHBoxLayout;
        auto *rev = new QPushButton(box);
        trSet(rev, "逆順");
        connect(rev, &QPushButton::clicked, this, [this] {
            gradient_ = gradient_.reversed();
            gradientReversed_ = !gradientReversed_;
            gradBar_->setPalette(gradient_);
            gradientPicked();
        });
        auto *rnd = new QPushButton(box);
        trSet(rnd, "ランダム");
        connect(rnd, &QPushButton::clicked, this, [this] {
            static uint64_t seed = 12345;
            seed = seed * 6364136223846793005ULL + 1442695040888963407ULL;
            gradient_ = fsx::GradientPalette::random(seed);
            gradBar_->setPalette(gradient_);
            gradientPicked();
        });
        row->addWidget(rev);
        row->addWidget(rnd);
        row->addStretch(1);
        v->addLayout(row);
    }

    densitySlider_ = new ParamSlider("色の繰り返し", 0.05, 8, colors_.density, 3, box);
    offsetSlider_ = new ParamSlider("色のずらし", 0, 1, colors_.offset, 3, box);
    connect(densitySlider_, &ParamSlider::valueChanged, this, [this](double d) {
        colors_.density = d;
        scheduleRender();
    });
    connect(offsetSlider_, &ParamSlider::valueChanged, this, [this](double d) {
        colors_.offset = d;
        scheduleRender();
    });
    v->addWidget(densitySlider_);
    v->addWidget(offsetSlider_);

    mappingBox_ = new ChoiceBox(box);
    mappingBox_->setChoices({fsx::colorMappingName(fsx::ColorMapping::Linear),
                             fsx::colorMappingName(fsx::ColorMapping::Sqrt),
                             fsx::colorMappingName(fsx::ColorMapping::Log)});
    connect(mappingBox_, &QComboBox::currentIndexChanged, this, [this](int i) {
        colors_.mapping = fsx::ColorMapping(i);
        if (!loading_) scheduleRender();
    });
    {
        auto *row = new QHBoxLayout;
        auto *lb = new QLabel(box);
        trSet(lb, "色の割り当て");
        lb->setMinimumWidth(100);
        row->addWidget(lb);
        row->addWidget(mappingBox_, 1);
        mappingRow_ = new QWidget(box);
        row->setContentsMargins(0, 0, 0, 0);
        mappingRow_->setLayout(row);
        v->addWidget(mappingRow_);
    }
    return box;
}

QWidget *FractalPane::buildMethodGroup() {
    auto *box = new QGroupBox;
    trSet(box, "着色方式");
    auto *v = new QVBoxLayout(box);
    v->setSpacing(3);

    methodBox_ = new ChoiceBox(box);
    {
        std::vector<const char *> names;
        for (int i = 0; i < fsx::colorMethodCount(); i++) names.push_back(fsx::colorMethodName(fsx::ColorMethod(i)));
        methodBox_->setChoices(names);
    }
    connect(methodBox_, &QComboBox::currentIndexChanged, this, [this](int i) {
        colors_.method = fsx::ColorMethod(i);
        updateMethodVisibility();
        if (!loading_) scheduleRender();
    });
    v->addWidget(methodBox_);

    methodHelp_ = new QLabel(box);
    methodHelp_->setWordWrap(true);
    {
        QFont f = methodHelp_->font();
        f.setPointSizeF(f.pointSizeF() - 0.5);
        methodHelp_->setFont(f);
    }
    methodHelp_->setStyleSheet("color: #888;");
    v->addWidget(methodHelp_);

    trapXSlider_ = new ParamSlider("トラップ中心 X", -2, 2, colors_.trapX, 3, box);
    trapYSlider_ = new ParamSlider("トラップ中心 Y", -2, 2, colors_.trapY, 3, box);
    trapRSlider_ = new ParamSlider("トラップ半径", 0.01, 2, colors_.trapRadius, 3, box);
    stripeSlider_ = new ParamSlider("ストライプの密度", 1, 30, colors_.stripeDensity, 2, box);
    cellsSlider_ = new ParamSlider("模様の細かさ", 1, 24, colors_.patternCells, 0, box);
    petalsSlider_ = new ParamSlider("花びらの数", 3, 16, colors_.petals, 0, box);
    patLineSlider_ = new ParamSlider("縁取りの太さ", 0, 3, colors_.patternLine, 2, box);
    patSizeSlider_ = new ParamSlider("模様の大きさ", 0.2, 1.2, colors_.patternSize, 2, box);

    auto hook = [this](ParamSlider *s, double *dst) {
        connect(s, &ParamSlider::valueChanged, this, [this, dst](double d) {
            *dst = d;
            scheduleRender();
        });
    };
    hook(trapXSlider_, &colors_.trapX);
    hook(trapYSlider_, &colors_.trapY);
    hook(trapRSlider_, &colors_.trapRadius);
    hook(stripeSlider_, &colors_.stripeDensity);
    hook(patLineSlider_, &colors_.patternLine);
    hook(patSizeSlider_, &colors_.patternSize);
    connect(cellsSlider_, &ParamSlider::valueChanged, this, [this](double d) {
        colors_.patternCells = int(d + 0.5);
        scheduleRender();
    });
    connect(petalsSlider_, &ParamSlider::valueChanged, this, [this](double d) {
        colors_.petals = int(d + 0.5);
        scheduleRender();
    });

    for (ParamSlider *s : {trapXSlider_, trapYSlider_, trapRSlider_, stripeSlider_,
                           cellsSlider_, petalsSlider_, patLineSlider_, patSizeSlider_})
        v->addWidget(s);

    interiorByMethodBox_ = new QCheckBox(box);
    trSet(interiorByMethodBox_, "内部も方式で塗る");
    connect(interiorByMethodBox_, &QCheckBox::toggled, this, [this](bool on) {
        colors_.interiorByMethod = on;
        if (!loading_) scheduleRender();
    });
    v->addWidget(interiorByMethodBox_);
    return box;
}

QWidget *FractalPane::buildToneGroup() {
    auto *box = new QGroupBox;
    trSet(box, "仕上げ");
    auto *v = new QVBoxLayout(box);
    v->setSpacing(3);

    hillshadeSlider_ = new ParamSlider("陰影", 0, 1.5, colors_.hillshade, 2, box);
    specularSlider_ = new ParamSlider("つやの強さ", 0, 1.5, colors_.specular, 2, box);
    shininessSlider_ = new ParamSlider("つやの固さ", 1, 120, colors_.shininess, 0, box);
    slopeStrengthSlider_ = new ParamSlider("スロープの強さ", 0, 3, colors_.slopeStrength, 2, box);
    slopeAngleSlider_ = new ParamSlider("光の向き(°)", 0, 360, colors_.slopeAngle, 0, box);
    contourStrengthSlider_ = new ParamSlider("等高線の濃さ", 0, 1, colors_.contourStrength, 2, box);
    grainSlider_ = new ParamSlider("粒の細かさ", 0, 1, colors_.grain, 2, box);
    exposureSlider_ = new ParamSlider("明るさ", -2, 2, colors_.exposure, 2, box);
    contrastSlider_ = new ParamSlider("コントラスト", -1, 1, colors_.contrast, 2, box);
    saturationSlider_ = new ParamSlider("彩度", -1, 1, colors_.saturation, 2, box);
    gammaSlider_ = new ParamSlider("ガンマ", 0.3, 3, colors_.gamma, 2, box);

    auto hook = [this](ParamSlider *s, double *dst) {
        connect(s, &ParamSlider::valueChanged, this, [this, dst](double d) {
            *dst = d;
            scheduleRender();
        });
    };
    hook(hillshadeSlider_, &colors_.hillshade);
    hook(specularSlider_, &colors_.specular);
    hook(shininessSlider_, &colors_.shininess);
    hook(slopeStrengthSlider_, &colors_.slopeStrength);
    hook(slopeAngleSlider_, &colors_.slopeAngle);
    hook(contourStrengthSlider_, &colors_.contourStrength);
    hook(grainSlider_, &colors_.grain);
    hook(exposureSlider_, &colors_.exposure);
    hook(contrastSlider_, &colors_.contrast);
    hook(saturationSlider_, &colors_.saturation);
    hook(gammaSlider_, &colors_.gamma);

    v->addWidget(hillshadeSlider_);
    v->addWidget(specularSlider_);
    v->addWidget(shininessSlider_);
    v->addWidget(slopeStrengthSlider_);
    v->addWidget(slopeAngleSlider_);

    {
        auto *row = new QHBoxLayout;
        auto *lb = new QLabel(box);
        trSet(lb, "等高線の本数");
        lb->setMinimumWidth(isTouchUI() ? 70 : 132);
        row->addWidget(lb);
        contourSpin_ = new QSpinBox(box);
        contourSpin_->setRange(0, 200);
        contourSpin_->setValue(colors_.contours);
        connect(contourSpin_, &QSpinBox::valueChanged, this, [this](int n) {
            colors_.contours = n;
            scheduleRender();
        });
        row->addWidget(contourSpin_, 1);
        v->addLayout(row);
    }
    v->addWidget(contourStrengthSlider_);
    v->addWidget(grainSlider_);
    v->addWidget(exposureSlider_);
    v->addWidget(contrastSlider_);
    v->addWidget(saturationSlider_);
    v->addWidget(gammaSlider_);

    {
        auto *row = new QHBoxLayout;
        ditherBox_ = new QCheckBox(box);
        trSet(ditherBox_, "階調の段差をならす");
        connect(ditherBox_, &QCheckBox::toggled, this, [this](bool on) {
            colors_.dither = on;
            if (!loading_) scheduleRender();
        });
        if (isTouchUI()) {
            v->addWidget(ditherBox_);   // 英語では 1 行に収まらないので分ける
        } else {
            row->addWidget(ditherBox_);
        }

        auto *lb = new QLabel(box);
        trSet(lb, "内部の色");
        row->addWidget(lb);
        auto *sw = new ColorSwatch(box);
        sw->setRGB(colors_.interior);
        connect(sw, &ColorSwatch::colorChanged, this, [this](const fsx::RGB &c) {
            colors_.interior = c;
            scheduleRender();
        });
        row->addWidget(sw);
        row->addStretch(1);
        v->addLayout(row);
    }
    return box;
}

// ======================================================================
//  状態 → UI
// ======================================================================
void FractalPane::updateMethodVisibility() {
    bool trap = fsx::colorMethodUsesTrap(colors_.method);
    bool pattern = fsx::colorMethodIsPattern(colors_.method);
    bool stripe = (colors_.method == fsx::ColorMethod::Stripe);
    bool slope = (colors_.method == fsx::ColorMethod::Slope);

    trapXSlider_->setVisible(trap);
    trapYSlider_->setVisible(trap);
    trapRSlider_->setVisible(trap);
    stripeSlider_->setVisible(stripe);
    cellsSlider_->setVisible(pattern);
    petalsSlider_->setVisible(colors_.method == fsx::ColorMethod::Flowers);
    patLineSlider_->setVisible(pattern);
    patSizeSlider_->setVisible(pattern);
    slopeStrengthSlider_->setVisible(slope);
    slopeAngleSlider_->setVisible(slope);
    interiorByMethodBox_->setVisible(fsx::colorMethodCanColorInterior(colors_.method));

    const char *help = fsx::colorMethodHelp(colors_.method);
    trWatch(methodHelp_, [this, help] { methodHelp_->setText(TQ(help)); });
}

void FractalPane::syncUIFromState() {
    loading_ = true;
    modeBox_->setIndexQuiet(int(mode_));
    reliefPanel_->sync();
    spacePanel_->sync();
    buddhaPanel_->sync();
    moviePanel_->sync();
    formulaEdit_->setText(QString::fromUtf8(settings_.formula.c_str()));
    z0Edit_->setText(QString::fromUtf8(settings_.z0.c_str()));
    juliaBox_->setChecked(settings_.julia);
    convergenceBox_->setChecked(settings_.convergence);
    cReSlider_->setValueQuiet(settings_.cRe);
    cImSlider_->setValueQuiet(settings_.cIm);
    cReSlider_->setEnabled(settings_.julia);
    cImSlider_->setEnabled(settings_.julia);
    maxIterSpin_->setValue(settings_.maxIter);
    autoIterBox_->setChecked(settings_.autoIter);
    precisionBox_->setIndexQuiet(int(settings_.precision));
    ssBox_->setIndexQuiet(std::max(0, std::min(3, settings_.supersample - 1)));
    periodicityBox_->setChecked(settings_.periodicity);
    bailoutSlider_->setValueQuiet(settings_.bailout);

    densitySlider_->setValueQuiet(colors_.density);
    offsetSlider_->setValueQuiet(colors_.offset);
    mappingBox_->setIndexQuiet(int(colors_.mapping));
    methodBox_->setIndexQuiet(int(colors_.method));
    trapXSlider_->setValueQuiet(colors_.trapX);
    trapYSlider_->setValueQuiet(colors_.trapY);
    trapRSlider_->setValueQuiet(colors_.trapRadius);
    stripeSlider_->setValueQuiet(colors_.stripeDensity);
    cellsSlider_->setValueQuiet(colors_.patternCells);
    petalsSlider_->setValueQuiet(colors_.petals);
    patLineSlider_->setValueQuiet(colors_.patternLine);
    patSizeSlider_->setValueQuiet(colors_.patternSize);
    interiorByMethodBox_->setChecked(colors_.interiorByMethod);

    hillshadeSlider_->setValueQuiet(colors_.hillshade);
    specularSlider_->setValueQuiet(colors_.specular);
    shininessSlider_->setValueQuiet(colors_.shininess);
    slopeStrengthSlider_->setValueQuiet(colors_.slopeStrength);
    slopeAngleSlider_->setValueQuiet(colors_.slopeAngle);
    contourSpin_->setValue(colors_.contours);
    contourStrengthSlider_->setValueQuiet(colors_.contourStrength);
    grainSlider_->setValueQuiet(colors_.grain);
    exposureSlider_->setValueQuiet(colors_.exposure);
    contrastSlider_->setValueQuiet(colors_.contrast);
    saturationSlider_->setValueQuiet(colors_.saturation);
    gammaSlider_->setValueQuiet(colors_.gamma);
    ditherBox_->setChecked(colors_.dither);

    gradBar_->setPalette(gradient_);
    updateMethodVisibility();
    loading_ = false;
}

// ======================================================================
//  表示方式
// ======================================================================
void FractalPane::setMode(fsx::Mode m) {
    if (mode_ == m) return;
    mode_ = m;
    interacting_ = false;
    settle_->stop();
    modeBox_->setIndexQuiet(int(m));
    updateModeUI();
    updateRegionLabels();
    info_->setMethod(QString());
    wanted_ = serial_ + 1;     // 前の表示方式の絵が後から届いても、もう使わない
    scheduleRender();
}

void FractalPane::updateModeUI() {
    const bool space = mode_ == fsx::Mode::Space, buddha = mode_ == fsx::Mode::Buddha;
    formulaGroup_->setVisible(!space);
    qualityGroup_->setVisible(!space && !buddha);
    methodGroup_->setVisible(!space && !buddha);
    toneGroup_->setVisible(!space && !buddha);
    reliefPanel_->setVisible(mode_ == fsx::Mode::Relief);
    spacePanel_->setVisible(space);
    buddhaPanel_->setVisible(buddha);
    for (QWidget *w : {static_cast<QWidget *>(densitySlider_), static_cast<QWidget *>(offsetSlider_), mappingRow_})
        w->setVisible(!space && !buddha);
    view_->setKind(space ? ImageView::Kind::Space : mode_ == fsx::Mode::Relief ? ImageView::Kind::Relief : ImageView::Kind::Plane);
    info_->setProgress(-1);
    if (space) cameraUI_->setCamera(&camera_, 0.001, 20, 5, 100);
    else if (mode_ == fsx::Mode::Relief) cameraUI_->setCamera(&reliefCamera_, 0.05, 10, 10, 90);
    else cameraUI_->setCamera(nullptr, 0.05, 10, 10, 90);
    undoButton_->setEnabled(space ? !history3D_.empty() : !history2D_.empty());
    moviePanel_->sync();
}

fsx::Scene FractalPane::scene() const {
    fsx::Scene s;
    s.mode = mode_;
    s.settings = settings_;
    s.region = region_;
    s.baseScale = baseRegion_.scale;
    s.colors = colors_;
    s.gradient = gradient_;
    s.relief = relief_;
    s.reliefCamera = reliefCamera_;
    s.settings3D = settings3D_;
    s.camera = camera_;
    s.buddha = buddha_;
    return s;
}

void FractalPane::pushHistory() {
    if (mode_ == fsx::Mode::Space) {
        if (history3D_.empty() || !(history3D_.back() == camera_)) history3D_.push_back(camera_);
        if (history3D_.size() > 100) history3D_.erase(history3D_.begin());
    } else {
        history2D_.push_back(region_);
        if (history2D_.size() > 100) history2D_.erase(history2D_.begin());
    }
    undoButton_->setEnabled(true);
}

void FractalPane::undoView() {
    if (mode_ == fsx::Mode::Space) {
        if (history3D_.empty()) return;
        camera_ = history3D_.back();
        history3D_.pop_back();
        undoButton_->setEnabled(!history3D_.empty());
    } else {
        if (history2D_.empty()) return;
        region_ = history2D_.back();
        history2D_.pop_back();
        undoButton_->setEnabled(!history2D_.empty());
    }
    wanted_ = serial_ + 1;
    updateRegionLabels();
    scheduleRender();
}

/// 末尾のゼロを落として読みやすくする（-0.600000000000000000000000 → -0.6）
static std::string trimZeros(const std::string &v) {
    if (v.find('.') == std::string::npos) return v;
    size_t end = v.size();
    while (end > 0 && v[end - 1] == '0') end--;
    if (end > 0 && v[end - 1] == '.') end--;
    return end == 0 ? "0" : v.substr(0, end);
}

static QString regionLine(const std::string &cx, const std::string &cy, double mag) {
    std::string s = fsx::TF("中心 %s, %s ／ 倍率 %.4g 倍", cx.c_str(), cy.c_str(), mag);
    return QString::fromUtf8(s.c_str());
}

static QString cameraLine(const fsx::Camera3D &c) {
    const double deg = 57.29577951308232;
    return Q(fsx::TF("注視点 %.5g, %.5g, %.5g\n距離 %.4g  方位 %.1f°  仰角 %.1f°", c.tx, c.ty, c.tz, c.distance, c.yaw * deg, c.pitch * deg));
}

QString FractalPane::regionText() const {
    if (mode_ == fsx::Mode::Space) return cameraLine(camera_);
    return regionLine(trimZeros(region_.cx), trimZeros(region_.cy),
                      baseRegion_.scale / std::max(1e-300, region_.scale));
}

/// 絵の上には先頭の 23 文字だけ出す（深い拡大では数百桁になるため。macOS 版と同じ）
void FractalPane::updateRegionLabels() {
    moviePanel_->refreshNotes();
    if (mode_ == fsx::Mode::Space) { info_->setRegion(cameraLine(camera_)); return; }
    info_->setRegion(regionLine(trimZeros(region_.cx).substr(0, 23), trimZeros(region_.cy).substr(0, 23),
                                baseRegion_.scale / std::max(1e-300, region_.scale)));
}

// ======================================================================
//  見本と配色
// ======================================================================
void FractalPane::applyPreset(int i) {
    const auto &ps = fsx::formulaPresets();
    if (i < 0 || i >= int(ps.size())) return;
    const fsx::FormulaPreset &p = ps[size_t(i)];
    settings_.formula = p.formula;
    settings_.z0 = p.z0;
    settings_.julia = p.julia;
    settings_.cRe = p.cRe;
    settings_.cIm = p.cIm;
    settings_.convergence = p.convergence;
    settings_.bailout = p.bailout;
    settings_.maxIter = p.maxIter;
    region_ = fsx::Region2D(p.cx, p.cy, p.scale);
    baseRegion_ = region_;
    history2D_.clear();
    undoButton_->setEnabled(false);
    syncUIFromState();
    updateRegionLabels();
    scheduleRender();
}

void FractalPane::applyGradient(int i) {
    const auto &ps = fsx::GradientPalette::presets();
    if (i < 0 || i >= int(ps.size())) return;
    gradient_ = ps[size_t(i)];
    if (gradientReversed_) gradient_ = gradient_.reversed();
    gradBar_->setPalette(gradient_);
    gradientPicked();
}

void FractalPane::gradientPicked() {
    // ブッダブロは、層の色で塗っている間はグラデーションを使わない。選んでも何も変わらないことが無いように、切り替える
    if (mode_ == fsx::Mode::Buddha && !buddha_.gradientOn()) {
        buddha_.setGradientOn(true);
        buddhaPanel_->sync();
    }
    scheduleRender();
}

std::vector<uint32_t> FractalPane::currentLut() const { return gradient_.packedLut(2048); }

// ======================================================================
//  描画の注文
// ======================================================================
void FractalPane::scheduleRender() {
    if (loading_) return;
    note_.clear();
    cameraUI_->sync();
    if (interacting_) {
        // 向きを変えている間は、待たずに次々に描く
        if (!debounce_->isActive() || debounce_->interval() > 16) debounce_->start(16);
        return;
    }
    if (isTouchUI()) {
        // 指でスライダを動かしている間も絵が付いてくるように、待たずに短い間隔で頼む
        if (!debounce_->isActive()) debounce_->start(40);
        return;
    }
    debounce_->start(120);
}

/// 指で使う画面は 1 点が細かい（Pixel 4 は 2.75 倍）ので、実際の画素数で計算する。
/// ただし多すぎると待たされるので、iPhone 版と同じく上限を決めておく
QSize FractalPane::renderSize() const {
    double w = view_->width(), h = view_->height();
    if (isTouchUI() && w > 0 && h > 0) {
        double k = std::min(devicePixelRatioF(), std::sqrt(1.7e6 / (w * h)));
        k = std::max(1.0, k);
        w *= k;
        h *= k;
    }
    return QSize(int(w + 0.5), int(h + 0.5));
}

void FractalPane::pushToWorker() {
    const QSize size = renderSize();
    if (size.width() <= 0 || size.height() <= 0) return;
    if (token_) token_->cancel();
    token_ = std::make_shared<fsx::CancelToken>();

    FractalWorker::Request r;
    r.scene = scene();
    r.interacting = interacting_ && threeD();
    r.lut = currentLut();
    r.width = size.width();
    r.height = size.height();
    if (isTouchUI()) {
        r.draft = true;
        r.quickPixels = 200000;
        r.reliefCells = 2.5e6;
        // なめらかさの点の数にも上限を設ける（書き出すときは指定どおりに計算する）
        double n = double(size.width()) * size.height();
        int &ss = r.scene.settings.supersample;
        while (ss > 1 && n * ss * ss > 7e6) ss--;
    }
    r.serial = ++serial_;
    r.token = token_;

    if (!r.interacting && note_.isEmpty()) setStatus(TQ("計算中…"));
    if (mode_ != fsx::Mode::Buddha) info_->setProgress(-1);
    FractalWorker *worker = worker_;
    QMetaObject::invokeMethod(worker, [worker, r] { worker->run(r); }, Qt::QueuedConnection);
}

void FractalPane::onProduced(const RenderResult &r) {
    if (r.serial < shown_ || r.serial < wanted_ || r.mode != mode_) return;
    shown_ = r.serial;
    if (!r.image.isNull()) {
        view_->setImage(r.image);
        if (r.relief) reliefData_ = r.relief;
        if (r.depth) depth_ = r.depth;
    }
    if (!r.method.isEmpty()) info_->setMethod(r.method);
    info_->setProgress(r.progress);
    if (mode_ == fsx::Mode::Space) spacePanel_->refreshDevice();
    setStatus(note_.isEmpty() ? r.status : note_);
}

/// 状態の文を、絵の上の情報と窓の下の両方に出す
void FractalPane::setStatus(const QString &s) {
    info_->setStatus(s);
    emit statusChanged(s);
}

void FractalPane::onFailed(quint64, QString message) {
    setStatus(message);
}

// ======================================================================
//  表示の操作
// ======================================================================
/// 画面の縦横の比（高さ ÷ 幅）
double FractalPane::aspectHW() const { return double(std::max(1, view_->height())) / double(std::max(1, view_->width())); }

/// 絵の上の from にあった点が to へ動き、factor 倍になった。
/// 「from の点の座標」が、新しい範囲でも to に来るように中心を決める
void FractalPane::onMoved(QPointF from, QPointF to, double factor, QPointF onImage) {
    if (!(factor > 0)) return;
    pushHistory();
    if (mode_ == fsx::Mode::Relief) { moveRelief(from, to, factor, onImage); return; }
    int w = std::max(1, view_->width()), h = std::max(1, view_->height());
    double sx = region_.scale;
    double sy = region_.scale * double(h) / double(w);
    int dg = region_.digits();
    region_.cx = fsx::bigOffset(region_.cx, (from.x() - 0.5) * sx - (to.x() - 0.5) * sx / factor, dg);
    region_.cy = fsx::bigOffset(region_.cy, (0.5 - from.y()) * sy - (0.5 - to.y()) * sy / factor, dg);
    region_.scale = std::max(1e-300, sx / factor);
    wanted_ = serial_ + 1;   // 動かす前に頼んだ絵が後から届いても、もう使わない
    updateRegionLabels();
    scheduleRender();
}

/// 範囲を囲んで拡大した（macOS 版と同じ）
void FractalPane::onAreaSelected(QPointF from, QPointF to, double factor, QPointF onImage) {
    if (!(factor > 0)) return;
    const bool space = mode_ == fsx::Mode::Space;
    auto addKey = [&] {
        if (space) keys3D_.push_back(camera_);
        else keys2D_.push_back(region_);
    };
    // 最初の 1 回は、拡大する前の表示も入れておく（そこから始まる動画になる）
    if (autoKey_ && (space ? keys3D_.empty() : keys2D_.empty())) addKey();
    if (space) {
        pushHistory();
        fsx::Vec3 hit;
        if (depth_ && fsx::pickSpace(depth_->depth, depth_->width, depth_->height, depth_->camera, from.x(), from.y(), hit))
            camera_.retarget(hit);
        camera_.distance = std::max(1e-6, camera_.distance / factor);
        spacePanel_->sync();
        updateRegionLabels();
        scheduleRender();
    } else {
        onMoved(from, to, factor, onImage);
    }
    if (autoKey_) {
        addKey();
        moviePanel_->refreshKeys();
    }
}

/// 高低差で絵を動かしたあとの表示範囲。
/// 触れた地形の点が、離した所（同じ高さの水平面の上）に来るように範囲をずらす。
/// カメラは動かさず、複素平面の範囲のほうを変えるので、拡大しても細部が出る
void FractalPane::moveRelief(QPointF from, QPointF to, double factor, QPointF onImage) {
    const double scale = std::max(1e-300, region_.scale / factor);
    const int W = std::max(1, view_->width()), H = std::max(1, view_->height());
    bool done = false;
    if (reliefData_) {
        const fsx::ReliefData &d = *reliefData_;
        const fsx::Camera3D &cam = reliefCamera_;
        const fsx::Vec3 eye = cam.position();
        const double wide = d.outer.empty() ? 1.0 : 6.0;     // まわりも描いているときは、そこもつかめる
        const double half = double(d.gw) / double(d.gh) * wide;
        // 画面の点の先にある、高さ y の水平面の点。地形の外は縁に寄せる
        auto onLevel = [&](QPointF p, double y, fsx::Vec3 &o) {
            const fsx::Vec3 v = cam.rayDirection(p.x(), p.y(), double(W) / H);
            if (std::fabs(v.y) < 1e-4) return false;
            const double t = (y - eye.y) / v.y;
            if (!(t > 0)) return false;
            const fsx::Vec3 q = eye + v * t;
            o = fsx::Vec3(std::max(-half, std::min(half, q.x)), y, std::max(-wide, std::min(wide, q.z)));
            return true;
        };
        // 前の操作の絵がまだ届いていないときは、いま出ている絵（＝前の地形）の上の位置で探す
        const bool same = d.region.cx == region_.cx && d.region.cy == region_.cy && d.region.scale == region_.scale;
        const QPointF seen = same ? from : onImage;
        fsx::Vec3 a, b;
        const bool hit = fsx::pickRelief(d, relief_, cam, W / 2 + 1, H / 2 + 1, seen.x(), seen.y(), a) || onLevel(seen, 0, a);
        if (hit && onLevel(to, a.y, b)) {
            double ax, ay, bx, by;
            fsx::reliefToComplex(d, a.x, a.z, ax, ay);
            fsx::reliefToComplex(d, b.x, b.z, bx, by);
            const double k = scale / d.region.scale;
            fsx::Region2D n = d.region;
            n.scale = scale;
            const int dg = n.digits();
            n.cx = fsx::bigOffset(d.region.cx, ax - bx * k, dg);
            n.cy = fsx::bigOffset(d.region.cy, ay - by * k, dg);
            region_ = n;
            done = true;
        }
    }
    if (!done) region_.scale = scale;
    wanted_ = serial_ + 1;
    updateRegionLabels();
    scheduleRender();
}

// ------------------------------------------------------------ 向き・カメラ
void FractalPane::beginInteraction() {
    interacting_ = true;
    settle_->start();
    updateRegionLabels();
    scheduleRender();
}

void FractalPane::onOrbit(double dx, double dy) {
    if (!threeD()) return;
    const bool relief = mode_ == fsx::Mode::Relief;
    fsx::Camera3D &c = relief ? reliefCamera_ : camera_;
    c.yaw -= dx * 0.008;
    c.pitch = std::max(relief ? 0.03 : -1.55, std::min(1.55, c.pitch + dy * 0.008));
    beginInteraction();
}

/// 立体をつかんだ。その点（物の表面。背景なら注視点と同じ奥行き）を、離すまで基準にする
void FractalPane::onGrab(double u, double v) {
    pushHistory();
    if (depth_ && fsx::pickSpace(depth_->depth, depth_->width, depth_->height, depth_->camera, u, v, grabbed_)) return;
    const fsx::Vec3 d = camera_.rayDirection(u, v, 1 / aspectHW());
    grabbed_ = camera_.position() + d * (camera_.distance / std::max(1e-3, d.dot(camera_.basis().fwd)));
}

void FractalPane::onPan(double dx, double dy) {
    const fsx::Camera3D::Basis b = camera_.basis();
    camera_.pan(dx, dy, aspectHW(), std::max(1e-9, (grabbed_ - b.pos).dot(b.fwd)));
    beginInteraction();
}

/// 立体をつまんだ。向きを変えずに、つかんだ点へ近づく・離れる（その点は画面の同じ所に留まる）
void FractalPane::onDolly(double factor, bool grabbed) {
    if (!(factor > 0)) return;
    const double f = std::max(factor, 1e-6 / camera_.distance);
    // ホイールのときは、つかんだ点が無いので注視点へ近づく
    if (grabbed) camera_.setTarget(grabbed_ + (camera_.target() - grabbed_) * f);
    camera_.distance *= f;
    beginInteraction();
}

void FractalPane::onPicked(double u, double v, Qt::KeyboardModifiers mods) {
    if (!(mods & Qt::AltModifier)) return;
    if (threeD()) {
        // その点を回転の中心にする（画面の見え方は変わらない）
        fsx::Vec3 hit;
        if (mode_ == fsx::Mode::Space) {
            if (!depth_ || !fsx::pickSpace(depth_->depth, depth_->width, depth_->height, depth_->camera, u, v, hit)) return;
            pushHistory();
            camera_.retarget(hit);
        } else {
            if (!reliefData_ || !fsx::pickRelief(*reliefData_, relief_, reliefCamera_, view_->width(), view_->height(), u, v, hit)) return;
            reliefCamera_.retarget(hit);
        }
        updateRegionLabels();
        scheduleRender();
        return;
    }
    if (settings_.julia) return;
    // Alt を押しながらクリックで、その点をジュリア集合の c にする
    int w = std::max(1, view_->width()), h = std::max(1, view_->height());
    double sx = region_.scale;
    double sy = region_.scale * double(h) / double(w);
    settings_.cRe = region_.cxDouble() + (u - 0.5) * sx;
    settings_.cIm = region_.cyDouble() + (0.5 - v) * sy;
    settings_.julia = true;
    settings_.z0 = "0";
    // ジュリア集合の全体が見える範囲に移る（macOS・iPhone 版と同じ）
    baseRegion_ = fsx::Region2D(0, 0, 3.6);
    region_ = baseRegion_;
    history2D_.clear();
    undoButton_->setEnabled(false);
    wanted_ = serial_ + 1;
    syncUIFromState();
    updateRegionLabels();
    scheduleRender();
    setStatus(Q(fsx::TF("ジュリア集合 c = %.8f %+.8fi", settings_.cRe, settings_.cIm)));
}

void FractalPane::resetView() {
    if (mode_ == fsx::Mode::Relief) {
        reliefCamera_ = fsx::reliefDefaultCamera();
        reliefPanel_->sync();
    } else if (mode_ == fsx::Mode::Space) {
        pushHistory();
        camera_ = fsx::spaceDefaultCamera(settings3D_.type);
        spacePanel_->sync();
    } else {
        pushHistory();
        region_ = baseRegion_;
    }
    updateRegionLabels();
    scheduleRender();
}

// ======================================================================
//  保存
// ======================================================================
void FractalPane::savePNG() {
    QImage img = view_->image();
    if (img.isNull()) return;
    QString path = withSuffix(QFileDialog::getSaveFileName(this, TQ("PNG で保存"), "fractal.png", "PNG (*.png)"), "png");
    if (path.isEmpty()) return;
    if (!writePNG(img, path))
        QMessageBox::warning(this, TQ("保存に失敗しました"), TQ("保存に失敗しました"));
}
