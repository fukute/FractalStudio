// 配色の帯と色見本
#pragma once
#include <QColor>
#include <QPushButton>
#include <QWidget>
#include <vector>

#include "fsx_color.h"

/// グラデーションを横長の帯で見せる
class GradientBar : public QWidget {
    Q_OBJECT
public:
    explicit GradientBar(QWidget *parent = nullptr);
    void setPalette(const fsx::GradientPalette &p);

protected:
    void paintEvent(QPaintEvent *) override;

private:
    std::vector<uint32_t> lut_;
};

/// 押すと色を選べる四角
class ColorSwatch : public QPushButton {
    Q_OBJECT
public:
    explicit ColorSwatch(QWidget *parent = nullptr);
    void setRGB(const fsx::RGB &c);
    fsx::RGB rgb() const { return rgb_; }

signals:
    void colorChanged(const fsx::RGB &c);

private:
    void choose();
    void restyle();
    fsx::RGB rgb_{0, 0, 0};
};

inline QColor toQColor(const fsx::RGB &c) {
    fsx::RGB k = c.clamped();
    return QColor::fromRgbF(qreal(k.r), qreal(k.g), qreal(k.b));
}
inline fsx::RGB fromQColor(const QColor &c) {
    return fsx::RGB(float(c.redF()), float(c.greenF()), float(c.blueF()));
}
