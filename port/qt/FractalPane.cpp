#include "FractalPane.h"

#include <QApplication>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QMessageBox>
#include <QScrollArea>
#include <QSplitter>
#include <QVBoxLayout>
#include <cmath>
#include <cstdio>

#include "GradientBar.h"
#include "Tr.h"
#include "fsx_l10n.h"

extern "C" {
#include "fcore.h"
}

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

    auto *infoRow = new QHBoxLayout;
    statusLabel_ = new QLabel(left);
    regionLabel_ = new QLabel(left);
    methodLabel_ = new QLabel(left);
    regionLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    for (QLabel *l : {statusLabel_, regionLabel_, methodLabel_}) {
        QFont f = l->font();
        f.setPointSizeF(f.pointSizeF() - 0.5);
        l->setFont(f);
        // 細い画面では切れてよい。窓の最小幅をここで決めさせない
        l->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    }
    infoRow->addWidget(regionLabel_, 1);
    infoRow->addWidget(methodLabel_);
    infoRow->addWidget(statusLabel_);
    lv->addLayout(infoRow);

    splitter_ = new QSplitter(Qt::Horizontal, this);
    splitter_->addWidget(left);
    splitter_->addWidget(buildPanel());
    splitter_->setStretchFactor(0, 1);
    splitter_->setStretchFactor(1, 0);
    splitter_->setSizes({900, 380});

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(4, 4, 4, 4);
    root->addWidget(splitter_);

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
    connect(debounce_, &QTimer::timeout, this, [this] { pushToWorker(view_->width(), view_->height()); });

    connect(view_, &ImageView::panned, this, &FractalPane::onPanned);
    connect(view_, &ImageView::zoomed, this, &FractalPane::onZoomed);
    connect(view_, &ImageView::picked, this, &FractalPane::onPicked);
    connect(view_, &ImageView::sizeChanged, this, [this](int, int) { scheduleRender(); });

    syncUIFromState();
    updateRegionLabels();
    scheduleRender();
}

FractalPane::~FractalPane() {
    if (token_) token_->cancel();
    thread_->quit();
    thread_->wait(3000);
}

// ======================================================================
//  右側のパネル
// ======================================================================
QWidget *FractalPane::buildPanel() {
    auto *inner = new QWidget;
    auto *v = new QVBoxLayout(inner);
    v->setContentsMargins(6, 6, 6, 6);
    v->setSpacing(8);
    v->addWidget(buildFormulaGroup());
    v->addWidget(buildQualityGroup());
    v->addWidget(buildPaletteGroup());
    v->addWidget(buildMethodGroup());
    v->addWidget(buildToneGroup());
    v->addStretch(1);

    auto *scroll = new QScrollArea;
    scroll->setWidget(inner);
    scroll->setWidgetResizable(true);
    // 細い画面（スマートフォンなど）では横にもずらせるようにする
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    scroll->setMinimumWidth(300);
    return scroll;
}

/// 横に並べるか、上下に積むか。細い画面ではパネルを下に回す
void FractalPane::setCompact(bool on) {
    if (!splitter_) return;
    Qt::Orientation want = on ? Qt::Vertical : Qt::Horizontal;
    if (splitter_->orientation() == want) return;
    splitter_->setOrientation(want);
    // 上下に積むときは、絵とパネルで高さを分け合う
    splitter_->setStretchFactor(0, on ? 3 : 1);
    splitter_->setStretchFactor(1, on ? 2 : 0);
    if (on) splitter_->setSizes({int(height() * 0.55), int(height() * 0.45)});
    else splitter_->setSizes({int(width() * 0.7), int(width() * 0.3)});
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
        lb->setMinimumWidth(132);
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

    {
        auto *row = new QHBoxLayout;
        auto *lb = new QLabel(box);
        trSet(lb, "書き出しの大きさ");
        row->addWidget(lb);
        outWidthSpin_ = new QSpinBox(box);
        outWidthSpin_->setRange(64, 20000);
        outWidthSpin_->setValue(2560);
        outWidthSpin_->setSingleStep(160);
        outHeightSpin_ = new QSpinBox(box);
        outHeightSpin_->setRange(64, 20000);
        outHeightSpin_->setValue(1600);
        outHeightSpin_->setSingleStep(160);
        row->addWidget(outWidthSpin_);
        auto *x = new QLabel("×", box);
        row->addWidget(x);
        row->addWidget(outHeightSpin_);
        v->addLayout(row);

        auto *row2 = new QHBoxLayout;
        auto *save = new QPushButton(box);
        trSet(save, "PNG で保存");
        connect(save, &QPushButton::clicked, this, &FractalPane::saveHighRes);
        auto *reset = new QPushButton(box);
        trSet(reset, "表示を戻す");
        connect(reset, &QPushButton::clicked, this, &FractalPane::resetView);
        row2->addWidget(save);
        row2->addWidget(reset);
        row2->addStretch(1);
        v->addLayout(row2);
    }
    return box;
}

QWidget *FractalPane::buildPaletteGroup() {
    auto *box = new QGroupBox;
    trSet(box, "配色");
    auto *v = new QVBoxLayout(box);
    v->setSpacing(3);

    gradientBox_ = new ChoiceBox(box);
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
            scheduleRender();
        });
        auto *rnd = new QPushButton(box);
        trSet(rnd, "ランダム");
        connect(rnd, &QPushButton::clicked, this, [this] {
            static uint64_t seed = 12345;
            seed = seed * 6364136223846793005ULL + 1442695040888963407ULL;
            gradient_ = fsx::GradientPalette::random(seed);
            gradBar_->setPalette(gradient_);
            scheduleRender();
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
        v->addLayout(row);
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
        lb->setMinimumWidth(132);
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
        row->addWidget(ditherBox_);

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

/// 末尾のゼロを落として読みやすくする（-0.600000000000000000000000 → -0.6）
static std::string trimZeros(const std::string &v) {
    if (v.find('.') == std::string::npos) return v;
    size_t end = v.size();
    while (end > 0 && v[end - 1] == '0') end--;
    if (end > 0 && v[end - 1] == '.') end--;
    return end == 0 ? "0" : v.substr(0, end);
}

void FractalPane::updateRegionLabels() {
    double mag = baseRegion_.scale / std::max(1e-300, region_.scale);
    std::string s = fsx::TF("中心 %s, %s ／ 倍率 %.4g 倍",
                            trimZeros(region_.cx).c_str(), trimZeros(region_.cy).c_str(), mag);
    regionLabel_->setText(QString::fromUtf8(s.c_str()));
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
    scheduleRender();
}

std::vector<uint32_t> FractalPane::currentLut() const { return gradient_.packedLut(2048); }

// ======================================================================
//  描画の注文
// ======================================================================
void FractalPane::scheduleRender() {
    if (loading_) return;
    debounce_->start();
}

void FractalPane::pushToWorker(int w, int h) {
    if (w <= 0 || h <= 0) return;
    if (token_) token_->cancel();
    token_ = std::make_shared<fsx::CancelToken>();

    FractalWorker::Request r;
    r.settings = settings_;
    r.region = region_;
    r.baseScale = baseRegion_.scale;
    r.colors = colors_;
    r.lut = currentLut();
    r.width = w;
    r.height = h;
    r.serial = ++serial_;
    r.token = token_;

    emit statusChanged(TQ("計算中…"));
    FractalWorker *worker = worker_;
    QMetaObject::invokeMethod(worker, [worker, r] { worker->run(r); }, Qt::QueuedConnection);
}

void FractalPane::onProduced(quint64 serial, QImage image, QString status, int method, int digits) {
    if (serial < shown_) return;
    shown_ = serial;
    view_->setImage(image);
    statusLabel_->setText(status);
    std::string m = fsx::TF("%s / %d桁", fsx::T(fsx::methodName(method)), digits);
    methodLabel_->setText(QString::fromUtf8(m.c_str()));
    emit statusChanged(status);
}

void FractalPane::onFailed(quint64, QString message) {
    statusLabel_->setText(message);
    emit statusChanged(message);
}

// ======================================================================
//  表示の操作
// ======================================================================
std::string FractalPane::offsetCoord(const std::string &v, double delta, int digits) {
    char buf[1024];
    if (fc_bf_offset(v.c_str(), delta, digits, buf, int(sizeof buf))) return buf;
    // 多倍長で足せなかったときは倍精度で
    char d[64];
    std::snprintf(d, sizeof d, "%.17g", std::atof(v.c_str()) + delta);
    return d;
}

void FractalPane::onPanned(double dxFrac, double dyFrac) {
    int w = std::max(1, view_->width()), h = std::max(1, view_->height());
    double sx = region_.scale;
    double sy = region_.scale * double(h) / double(w);
    int dg = region_.digits();
    // 絵を右へ引いたら、見ている場所は左へ動く
    region_.cx = offsetCoord(region_.cx, -dxFrac * sx, dg);
    region_.cy = offsetCoord(region_.cy, dyFrac * sy, dg);
    updateRegionLabels();
    scheduleRender();
}

void FractalPane::onZoomed(double factor, double u, double v) {
    if (factor <= 0) return;
    int w = std::max(1, view_->width()), h = std::max(1, view_->height());
    double sx = region_.scale;
    double sy = region_.scale * double(h) / double(w);
    double k = 1.0 - 1.0 / factor;
    int dg = region_.digits();
    region_.cx = offsetCoord(region_.cx, (u - 0.5) * sx * k, dg);
    region_.cy = offsetCoord(region_.cy, (0.5 - v) * sy * k, dg);
    region_.scale = sx / factor;
    if (region_.scale < 1e-300) region_.scale = 1e-300;
    updateRegionLabels();
    scheduleRender();
}

void FractalPane::onPicked(double u, double v, Qt::KeyboardModifiers mods) {
    if (!(mods & Qt::AltModifier)) return;
    // Alt を押しながらクリックで、その点をジュリア集合の c にする
    int w = std::max(1, view_->width()), h = std::max(1, view_->height());
    double sx = region_.scale;
    double sy = region_.scale * double(h) / double(w);
    settings_.cRe = region_.cxDouble() + (u - 0.5) * sx;
    settings_.cIm = region_.cyDouble() + (0.5 - v) * sy;
    settings_.julia = true;
    syncUIFromState();
    scheduleRender();
}

void FractalPane::resetView() {
    region_ = baseRegion_;
    updateRegionLabels();
    scheduleRender();
}

// ======================================================================
//  保存
// ======================================================================
void FractalPane::savePNG() {
    QImage img = view_->image();
    if (img.isNull()) return;
    QString path = QFileDialog::getSaveFileName(this, TQ("PNG で保存"), "fractal.png", "PNG (*.png)");
    if (path.isEmpty()) return;
    if (!img.save(path, "PNG"))
        QMessageBox::warning(this, TQ("保存に失敗しました"), TQ("保存に失敗しました"));
}

void FractalPane::saveHighRes() {
    int w = outWidthSpin_->value(), h = outHeightSpin_->value();
    QString path = QFileDialog::getSaveFileName(this, TQ("PNG で保存"), "fractal.png", "PNG (*.png)");
    if (path.isEmpty()) return;

    std::string s = fsx::TF("高解像度で生成中… %d×%d", w, h);
    statusLabel_->setText(QString::fromUtf8(s.c_str()));
    QApplication::setOverrideCursor(Qt::WaitCursor);
    QApplication::processEvents();

    std::string err;
    std::unique_ptr<fsx::CompiledFormula> f(
        fsx::CompiledFormula::compile(settings_.formula, settings_.z0, err));
    QImage out;
    if (f) {
        fsx::IterationMap m;
        if (fsx::computeAA(*f, settings_, region_, baseRegion_.scale, w, h, nullptr, &colors_, m)) {
            int ow = 0, oh = 0;
            std::vector<uint32_t> px = fsx::colorize(m, colors_, currentLut(), 0.0, ow, oh);
            if (!px.empty()) {
                QImage img(reinterpret_cast<const uchar *>(px.data()), ow, oh, ow * 4,
                           QImage::Format_RGBX8888);
                out = img.copy();
            }
        }
    }
    QApplication::restoreOverrideCursor();

    if (out.isNull() || !out.save(path, "PNG")) {
        statusLabel_->setText(TQ("保存に失敗しました"));
        return;
    }
    std::string ok = fsx::TF("保存しました: %s", QFileInfo(path).fileName().toUtf8().constData());
    statusLabel_->setText(QString::fromUtf8(ok.c_str()));
}

// ======================================================================
//  ライブラリ用
// ======================================================================
fsx::Snapshot FractalPane::snapshot() const {
    fsx::Snapshot s;
    s.mode = "平面 2D";
    s.region = region_;
    s.baseRegion = baseRegion_;
    s.settings = settings_;
    s.colors = colors_;
    s.gradient = gradient_;
    return s;
}

void FractalPane::applySnapshot(const fsx::Snapshot &s) {
    if (s.isNature()) return;
    region_ = s.region;
    baseRegion_ = s.baseRegion;
    settings_ = s.settings;
    colors_ = s.colors;
    gradient_ = s.gradient;
    gradientReversed_ = false;
    syncUIFromState();
    updateRegionLabels();
    scheduleRender();
}
