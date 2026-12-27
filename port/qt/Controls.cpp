#include "Controls.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QVBoxLayout>
#include <cmath>

#include "TouchUI.h"
#include "Tr.h"

static const int kSteps = 1000;

ParamSlider::ParamSlider(const char *jaLabel, double lo, double hi, double value, int decimals, QWidget *parent, bool twoLine)
    : QWidget(parent), lo_(lo), hi_(hi) {
    // 指で使う画面では、1 段目に名前と数値、2 段目に幅いっぱいのスライダを置く
    const bool touch = isTouchUI(), two = touch || twoLine;
    auto *row = new QHBoxLayout;
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(6);

    auto *name = new QLabel(this);
    // 幅をそろえると読みやすい。ただし細い画面でも収まる大きさにしておく
    if (!two) {
        name->setMinimumWidth(116);
        name->setMaximumWidth(116);
    }
    name->setWordWrap(two);   // 長い名前は折り返す
    if (two) name->setMinimumWidth(60);
    name->setTextInteractionFlags(Qt::NoTextInteraction);
    trWatch(name, [name, jaLabel] {
        QString t = TQ(jaLabel);
        name->setText(t);
        name->setToolTip(t);   // 長い名前は切れるので、全文はツールチップで
    });
    row->addWidget(name, two ? 1 : 0);

    slider_ = new QSlider(Qt::Horizontal, this);
    slider_->setRange(0, kSteps);
    slider_->setMinimumWidth(56);
    if (!two) row->addWidget(slider_, 1);

    spin_ = new QDoubleSpinBox(this);
    spin_->setDecimals(decimals);
    spin_->setRange(lo, hi);
    spin_->setKeyboardTracking(false);
    double span = hi - lo;
    if (decimals == 0) {
        spin_->setSingleStep(1);
    } else {
        double st = span / 200.0;
        double p = std::pow(10.0, -decimals);
        spin_->setSingleStep(st < p ? p : st);
    }
    spin_->setMinimumWidth(72);
    spin_->setMaximumWidth(96);
    if (touch) {
        spin_->setAlignment(Qt::AlignRight);
        spin_->setFixedHeight(30);
    }
    row->addWidget(spin_);

    auto *all = new QVBoxLayout(this);
    all->setContentsMargins(0, 1, 0, touch ? 5 : 1);
    all->setSpacing(0);
    all->addLayout(row);
    if (two) all->addWidget(slider_);

    setValueQuiet(value);

    connect(spin_, &QDoubleSpinBox::valueChanged, this, &ParamSlider::syncFromSpin);
    connect(slider_, &QSlider::valueChanged, this, &ParamSlider::syncFromSlider);
}

double ParamSlider::value() const { return spin_->value(); }

void ParamSlider::setRange(double lo, double hi) {
    lo_ = lo;
    hi_ = hi;
    guard_ = true;
    spin_->setRange(lo, hi);
    guard_ = false;
}

void ParamSlider::setValueQuiet(double v) {
    guard_ = true;
    spin_->setValue(v);
    double t = (hi_ > lo_) ? (v - lo_) / (hi_ - lo_) : 0.0;
    slider_->setValue(int(std::lround(t * kSteps)));
    guard_ = false;
}

void ParamSlider::setValue(double v) {
    if (std::fabs(v - spin_->value()) < 1e-12) return;
    setValueQuiet(v);
    emit valueChanged(spin_->value());
}

void ParamSlider::syncFromSpin() {
    if (guard_) return;
    guard_ = true;
    double v = spin_->value();
    double t = (hi_ > lo_) ? (v - lo_) / (hi_ - lo_) : 0.0;
    slider_->setValue(int(std::lround(t * kSteps)));
    guard_ = false;
    emit valueChanged(v);
}

void ParamSlider::syncFromSlider() {
    if (guard_) return;
    guard_ = true;
    double t = double(slider_->value()) / kSteps;
    double v = lo_ + t * (hi_ - lo_);
    if (spin_->decimals() == 0) v = std::lround(v);
    spin_->setValue(v);
    guard_ = false;
    emit valueChanged(spin_->value());
}

// --------------------------------------------------------------- ChoiceBox
ChoiceBox::ChoiceBox(QWidget *parent) : QComboBox(parent) {
    if (isTouchUI()) {
        enableFingerScroll(this);
        // 長い選択肢があっても、引き出しの幅からはみ出さないようにする
        setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        setMinimumContentsLength(4);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }
}

void ChoiceBox::setChoices(const std::vector<const char *> &jaItems) {
    ja_ = jaItems;
    int keep = currentIndex();
    trWatch(this, [this] {
        bool blocked = signalsBlocked();
        blockSignals(true);
        int cur = currentIndex();
        clear();
        for (const char *s : ja_) addItem(TQ(s));
        if (cur >= 0 && cur < count()) setCurrentIndex(cur);
        blockSignals(blocked);
    });
    if (keep >= 0 && keep < count()) setIndexQuiet(keep);
}

void ChoiceBox::setIndexQuiet(int i) {
    bool blocked = signalsBlocked();
    blockSignals(true);
    setCurrentIndex(i);
    blockSignals(blocked);
}
