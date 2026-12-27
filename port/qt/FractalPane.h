// 数式フラクタルの画面（macOS 版 Fractal/FractalView.swift に対応）
#pragma once
#include <QCheckBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QThread>
#include <QTimer>
#include <QWidget>
#include <memory>

#include "Controls.h"
#include "FractalWorker.h"
#include "ImageView.h"
#include "fsx_library.h"

class DrawerLayout;
class GradientBar;

class FractalPane : public QWidget {
    Q_OBJECT
public:
    explicit FractalPane(QWidget *parent = nullptr);
    ~FractalPane() override;

    /// いまの状態を 1 件分にまとめる（ライブラリ用）
    fsx::Snapshot snapshot() const;
    void applySnapshot(const fsx::Snapshot &s);
    QImage currentImage() const { return view_->image(); }

public:
    /// 細い画面向けに、パネルを下に回す
    void setCompact(bool on);
    DrawerLayout *drawer() const { return drawer_; }
    /// 計算を打ち切る（終わるとき）
    void stop() { debounce_->stop(); if (token_) token_->cancel(); }

public slots:
    void savePNG();
    void saveHighRes();
    void resetView();
    /// 中心座標と倍率（全桁）。コピー用
    QString regionText() const;
    void scheduleRender();

signals:
    void statusChanged(const QString &text);
    /// 使う人に必ず伝えたいこと（保存できた、など）
    void notice(const QString &text);

private slots:
    void onProduced(quint64 serial, QImage image, QString status, int method, int digits);
    void onFailed(quint64 serial, QString message);
    void onMoved(QPointF from, QPointF to, double factor);
    void onPicked(double u, double v, Qt::KeyboardModifiers mods);

private:
    QWidget *buildPanel();
    QWidget *buildFormulaGroup();
    QWidget *buildQualityGroup();
    QWidget *buildPaletteGroup();
    QWidget *buildMethodGroup();
    QWidget *buildToneGroup();

    void pushToWorker();
    /// 計算する絵の大きさ（画素）
    QSize renderSize() const;
    void syncUIFromState();
    void updateRegionLabels();
    void setStatus(const QString &s);
    void applyPreset(int i);
    void applyGradient(int i);
    void updateMethodVisibility();
    std::vector<uint32_t> currentLut() const;
    /// 中心座標を多倍長で動かす
    static std::string offsetCoord(const std::string &v, double delta, int digits);

    ImageView *view_ = nullptr;
    class DrawerLayout *drawer_ = nullptr;
    class InfoOverlay *info_ = nullptr;
    QLabel *methodHelp_ = nullptr;
    GradientBar *gradBar_ = nullptr;

    // 式
    ChoiceBox *presetBox_ = nullptr;
    QLineEdit *formulaEdit_ = nullptr;
    QLineEdit *z0Edit_ = nullptr;
    QCheckBox *juliaBox_ = nullptr;
    ParamSlider *cReSlider_ = nullptr;
    ParamSlider *cImSlider_ = nullptr;
    QCheckBox *convergenceBox_ = nullptr;

    // 品質
    QSpinBox *maxIterSpin_ = nullptr;
    QCheckBox *autoIterBox_ = nullptr;
    ChoiceBox *precisionBox_ = nullptr;
    ChoiceBox *ssBox_ = nullptr;
    QCheckBox *periodicityBox_ = nullptr;
    ParamSlider *bailoutSlider_ = nullptr;

    // 配色
    ChoiceBox *gradientBox_ = nullptr;
    ParamSlider *densitySlider_ = nullptr;
    ParamSlider *offsetSlider_ = nullptr;
    ChoiceBox *mappingBox_ = nullptr;

    // 着色方式
    ChoiceBox *methodBox_ = nullptr;
    ParamSlider *trapXSlider_ = nullptr;
    ParamSlider *trapYSlider_ = nullptr;
    ParamSlider *trapRSlider_ = nullptr;
    ParamSlider *stripeSlider_ = nullptr;
    ParamSlider *cellsSlider_ = nullptr;
    ParamSlider *petalsSlider_ = nullptr;
    ParamSlider *patLineSlider_ = nullptr;
    ParamSlider *patSizeSlider_ = nullptr;
    QCheckBox *interiorByMethodBox_ = nullptr;

    // 仕上げ
    ParamSlider *hillshadeSlider_ = nullptr;
    ParamSlider *specularSlider_ = nullptr;
    ParamSlider *shininessSlider_ = nullptr;
    ParamSlider *slopeStrengthSlider_ = nullptr;
    ParamSlider *slopeAngleSlider_ = nullptr;
    QSpinBox *contourSpin_ = nullptr;
    ParamSlider *contourStrengthSlider_ = nullptr;
    ParamSlider *grainSlider_ = nullptr;
    ParamSlider *exposureSlider_ = nullptr;
    ParamSlider *contrastSlider_ = nullptr;
    ParamSlider *saturationSlider_ = nullptr;
    ParamSlider *gammaSlider_ = nullptr;
    QCheckBox *ditherBox_ = nullptr;

    QSpinBox *outWidthSpin_ = nullptr;
    QSpinBox *outHeightSpin_ = nullptr;

    fsx::Settings2D settings_;
    fsx::Region2D region_{-0.6, 0.0, 3.6};
    fsx::Region2D baseRegion_{-0.6, 0.0, 3.6};
    fsx::ColorSettings colors_;
    fsx::GradientPalette gradient_;
    bool gradientReversed_ = false;

    QThread *thread_ = nullptr;
    FractalWorker *worker_ = nullptr;
    QTimer *debounce_ = nullptr;
    quint64 serial_ = 0;
    quint64 shown_ = 0;
    quint64 wanted_ = 0;   // これより前の注文の絵は、もう古い（表示を動かしたので）
    std::shared_ptr<fsx::CancelToken> token_;
    bool loading_ = false;
};
