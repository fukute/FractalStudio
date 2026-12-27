#include "GradientBar.h"

#include <QColorDialog>
#include <QPainter>

#include "TouchUI.h"
#include "Tr.h"

GradientBar::GradientBar(QWidget *parent) : QWidget(parent) {
    setMinimumHeight(18);
    setMaximumHeight(18);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void GradientBar::setPalette(const fsx::GradientPalette &p) {
    lut_ = p.packedLut(512);
    update();
}

void GradientBar::paintEvent(QPaintEvent *) {
    QPainter g(this);
    if (lut_.empty()) {
        g.fillRect(rect(), QColor(60, 60, 64));
        return;
    }
    int w = width(), h = height();
    for (int x = 0; x < w; x++) {
        size_t i = size_t(double(x) / std::max(1, w - 1) * double(lut_.size() - 1));
        uint32_t p = lut_[i];
        g.fillRect(x, 0, 1, h, QColor(int(p & 0xFF), int((p >> 8) & 0xFF), int((p >> 16) & 0xFF)));
    }
    g.setPen(QColor(0, 0, 0, 90));
    g.drawRect(0, 0, w - 1, h - 1);
}

// --------------------------------------------------------------- ColorSwatch
ColorSwatch::ColorSwatch(QWidget *parent) : QPushButton(parent) {
    setFixedSize(isTouchUI() ? QSize(46, 34) : QSize(30, 20));
    setCursor(Qt::PointingHandCursor);
    restyle();
    connect(this, &QPushButton::clicked, this, &ColorSwatch::choose);
    trTip(this, "押して色を選びます");
}

void ColorSwatch::setRGB(const fsx::RGB &c) {
    rgb_ = c;
    restyle();
}

void ColorSwatch::restyle() {
    QColor c = toQColor(rgb_);
    setStyleSheet(QString("QPushButton { background: %1; border: 1px solid #666; border-radius: 3px; }")
                      .arg(c.name()));
}

void ColorSwatch::choose() {
    // 親を自分にすると、色見本の見た目の指定（背景色）が窓のボタンにまで及んでしまう
    QColor c;
    if (isTouchUI()) {
        SmallColorDialog d(toQColor(rgb_), window());
        if (d.exec() != QDialog::Accepted) return;
        c = d.color();
    } else {
        c = QColorDialog::getColor(toQColor(rgb_), window(), TQ("色を選ぶ"));
        if (!c.isValid()) return;
    }
    rgb_ = fromQColor(c);
    restyle();
    emit colorChanged(rgb_);
}
