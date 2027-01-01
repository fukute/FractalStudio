#include "CameraOverlay.h"

#include <QEvent>
#include <QGridLayout>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QSettings>
#include <QSlider>
#include <QToolButton>
#include <algorithm>
#include <cmath>

#include "TouchUI.h"
#include "Tr.h"

static const char *kKey = "showsCameraSliders";
static const int kSteps = 1000;

namespace {
/// スライダの下に敷く、半透明の黒い角丸の板
class Plate : public QWidget {
public:
    using QWidget::QWidget;

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 165));
        p.drawRoundedRect(rect(), 8, 8);
    }
};

/// レンズの絞りの絵。押して出しているときは青くする
class LensButton : public QToolButton {
public:
    using QToolButton::QToolButton;
    bool on = false;

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(on ? QColor(0, 110, 230, 230) : QColor(0, 0, 0, underMouse() ? 200 : 150));
        p.drawRoundedRect(rect(), 8, 8);
        const double R = std::min(width(), height()) * 0.29, r = R * 0.5;
        p.translate(QRectF(rect()).center());
        p.setPen(QPen(Qt::white, std::max(1.4, R * 0.16), Qt::SolidLine, Qt::RoundCap));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(QPointF(0, 0), R, R);
        for (int i = 0; i < 6; i++) {
            // 内側の六角形の辺を、外の円まで延ばす
            const double a = i * M_PI / 3, b = a + M_PI / 3;
            const QPointF v(r * std::cos(a), r * std::sin(a)), w(r * std::cos(b), r * std::sin(b)), d = w - v;
            const double L = std::hypot(d.x(), d.y()), dx = d.x() / L, dy = d.y() / L;
            const double m = w.x() * dx + w.y() * dy, t = -m + std::sqrt(m * m + R * R - r * r);
            p.drawLine(v, w + QPointF(dx * t, dy * t));
        }
    }
};
}  // namespace

CameraOverlay::CameraOverlay(QWidget *host) : QObject(host), host_(host) {
    const bool touch = isTouchUI();
    open_ = QSettings().value(kKey, false).toBool();

    panel_ = new Plate(host);
    panel_->setObjectName("cameraPanel");
    auto *g = new QGridLayout(panel_);
    g->setContentsMargins(10, touch ? 4 : 6, 10, touch ? 4 : 6);
    g->setHorizontalSpacing(8);
    g->setVerticalSpacing(touch ? 0 : 4);
    g->setColumnStretch(1, 1);
    auto text = [&](int row, int col, Qt::Alignment a) {
        auto *l = new QLabel(panel_);
        l->setStyleSheet("QLabel { color: white; font-size: 12px; }");
        l->setAlignment(a | Qt::AlignVCenter);
        g->addWidget(l, row, col);
        return l;
    };
    auto slider = [&](int row, const char *name) {
        auto *s = new QSlider(Qt::Horizontal, panel_);
        s->setObjectName(name);
        s->setRange(0, kSteps);
        s->setMinimumWidth(60);
        g->addWidget(s, row, 1);
        return s;
    };
    distName_ = text(0, 0, Qt::AlignLeft);
    fovName_ = text(1, 0, Qt::AlignLeft);
    dist_ = slider(0, "cameraDistance");
    fov_ = slider(1, "cameraFov");
    distText_ = text(0, 2, Qt::AlignRight);
    fovText_ = text(1, 2, Qt::AlignRight);
    distText_->setMinimumWidth(44);

    auto *b = new LensButton(host);
    button_ = b;
    button_->setObjectName("cameraButton");
    button_->setCursor(Qt::PointingHandCursor);
    button_->setFixedSize(touch ? QSize(44, 44) : QSize(34, 34));
    // 親（絵を出している部品）は指とマウスの動きを自分で受け取る。ここで止めて、絵が動かないようにする
    for (QWidget *w : {static_cast<QWidget *>(button_), panel_}) w->setAttribute(Qt::WA_NoMousePropagation, true);
    panel_->setCursor(Qt::ArrowCursor);

    connect(button_, &QToolButton::clicked, this, [this] {
        setOpen(!open_);
        QSettings().setValue(kKey, open_);
    });
    connect(dist_, &QSlider::sliderPressed, this, [this] { dragging_ = false; });
    connect(dist_, &QSlider::sliderReleased, this, [this] { dragging_ = false; sync(); });
    connect(dist_, &QSlider::valueChanged, this, [this](int t) { distanceMoved(t); });
    connect(fov_, &QSlider::valueChanged, this, [this](int t) { fovMoved(t); });

    host->installEventFilter(this);
    trWatch(this, [this] {
        button_->setToolTip(TQ("カメラの距離と視野角"));
        distName_->setText(TQ("距離"));
        fovName_->setText(TQ("視野角"));
        place();
    });
    setOpen(open_);
}

void CameraOverlay::setCamera(fsx::Camera3D *cam, double nearest, double farthest, double fovLo, double fovHi) {
    cam_ = cam;
    near_ = nearest;
    far_ = farthest;
    fovLo_ = fovLo;
    fovHi_ = fovHi;
    dragging_ = false;
    button_->setVisible(cam_ != nullptr);
    setOpen(open_);
}

void CameraOverlay::setOpen(bool on) {
    open_ = on;
    static_cast<LensButton *>(button_)->on = on;
    button_->update();
    panel_->setVisible(open_ && cam_);
    sync();
    place();
}

void CameraOverlay::distanceRange(double &lo, double &hi) const {
    const double v = std::log10(std::max(1e-9, cam_->distance));
    lo = std::min(std::log10(near_), v);
    hi = std::max(std::log10(far_), v);
}

void CameraOverlay::sync() {
    if (!cam_ || !open_) return;
    quiet_ = true;
    if (!dragging_) {
        double lo, hi;
        distanceRange(lo, hi);
        dist_->setValue(int(std::lround((std::log10(std::max(1e-9, cam_->distance)) - lo) / (hi - lo) * kSteps)));
    }
    fov_->setValue(int(std::lround((cam_->fov - fovLo_) / (fovHi_ - fovLo_) * kSteps)));
    quiet_ = false;
    distText_->setText(QString::number(cam_->distance, 'g', 3));
    fovText_->setText(QString::number(cam_->fov, 'f', 0) + QString::fromUtf8("°"));
}

void CameraOverlay::distanceMoved(int t) {
    if (quiet_ || !cam_) return;
    if (!dragging_) {
        // 近い所ほど細かく動くように、対数で扱う。つかんだときの距離からの比で動かすので、
        // onGrab で注視点（と距離）が変わっても、つまみは跳ねない
        distanceRange(lo_, hi_);
        origin_ = std::log10(std::max(1e-9, cam_->distance));
        if (onGrab) onGrab();
        distance_ = cam_->distance;
        dragging_ = dist_->isSliderDown();
    }
    cam_->distance = std::max(1e-6, distance_ * std::pow(10.0, lo_ + (hi_ - lo_) * t / kSteps - origin_));
    if (onChange) onChange();
    sync();
}

void CameraOverlay::fovMoved(int t) {
    if (quiet_ || !cam_) return;
    cam_->fov = fovLo_ + (fovHi_ - fovLo_) * t / kSteps;
    if (onChange) onChange();
    sync();
}

void CameraOverlay::place() {
    const int m = 8, W = host_->width(), H = host_->height();
    button_->move(W - m - button_->width(), H - m - button_->height());
    const int w = std::min(isTouchUI() ? 340 : 300, W - 3 * m - button_->width());
    panel_->resize(std::max(w, 120), panel_->sizeHint().height());
    panel_->move(button_->x() - 6 - panel_->width(), H - m - panel_->height());
    panel_->raise();
    button_->raise();
}

bool CameraOverlay::eventFilter(QObject *o, QEvent *e) {
    if (o == host_ && (e->type() == QEvent::Resize || e->type() == QEvent::Show)) place();
    return QObject::eventFilter(o, e);
}
