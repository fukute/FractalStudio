#include "ImageView.h"

#include <QGestureEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPinchGesture>
#include <QResizeEvent>
#include <QWheelEvent>
#include <cmath>

ImageView::ImageView(QWidget *parent) : QWidget(parent) {
    setMinimumSize(240, 180);
    setCursor(Qt::OpenHandCursor);
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_OpaquePaintEvent, true);
    // 指でつまんで拡大できるようにする（タッチ画面・Android 用。マウスでも邪魔にならない）
    grabGesture(Qt::PinchGesture);
}

bool ImageView::event(QEvent *e) {
    if (e->type() == QEvent::Gesture) {
        auto *ge = static_cast<QGestureEvent *>(e);
        if (QGesture *g = ge->gesture(Qt::PinchGesture)) {
            if (handlePinch(static_cast<QPinchGesture *>(g))) return true;
        }
    }
    return QWidget::event(e);
}

/// 指でつまむ操作。少し動いてから送る（途中で何度も計算させない）
bool ImageView::handlePinch(QPinchGesture *g) {
    if (img_.isNull()) return false;
    if (g->state() == Qt::GestureStarted) pinchAcc_ = 1.0;

    pinchAcc_ *= g->scaleFactor();

    bool finished = (g->state() == Qt::GestureFinished || g->state() == Qt::GestureCanceled);
    if (!finished && std::fabs(std::log(pinchAcc_)) < 0.22) return true;   // まだ小さい
    if (std::fabs(std::log(pinchAcc_)) < 1e-6) return true;

    double u = 0.5, v = 0.5;
    toImageUV(mapFromGlobal(g->centerPoint().toPoint()), u, v);
    emit zoomed(pinchAcc_, u, v);
    pinchAcc_ = 1.0;
    return true;
}

void ImageView::setImage(const QImage &img) {
    img_ = img;
    dragOffset_ = QPoint(0, 0);
    update();
}

void ImageView::setFitToWindow(bool on) {
    fit_ = on;
    update();
}

void ImageView::setZoomFactor(double z) {
    if (z < 0.1) z = 0.1;
    if (z > 20) z = 20;
    zoom_ = z;
    update();
}

QRect ImageView::drawRect() const {
    if (img_.isNull()) return QRect();
    double iw = img_.width(), ih = img_.height();
    double vw = width(), vh = height();
    double s = fit_ ? std::min(vw / iw, vh / ih) : zoom_;
    int w = int(iw * s + 0.5), h = int(ih * s + 0.5);
    return QRect(int((vw - w) / 2), int((vh - h) / 2), w, h);
}

bool ImageView::toImageUV(const QPoint &p, double &u, double &v) const {
    QRect r = drawRect();
    if (r.width() <= 0 || r.height() <= 0) return false;
    u = double(p.x() - r.x()) / r.width();
    v = double(p.y() - r.y()) / r.height();
    return true;
}

void ImageView::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.fillRect(rect(), QColor(24, 24, 26));
    if (img_.isNull()) return;
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    QRect r = drawRect().translated(dragOffset_);
    p.drawImage(r, img_);
}

void ImageView::mousePressEvent(QMouseEvent *e) {
    if (e->button() != Qt::LeftButton) return;
    dragging_ = true;
    moved_ = false;
    pressPos_ = lastPos_ = e->pos();
    dragOffset_ = QPoint(0, 0);
    setCursor(Qt::ClosedHandCursor);
}

void ImageView::mouseMoveEvent(QMouseEvent *e) {
    if (!dragging_) return;
    QPoint d = e->pos() - pressPos_;
    if (!moved_ && (std::abs(d.x()) > 2 || std::abs(d.y()) > 2)) moved_ = true;
    dragOffset_ = d;
    lastPos_ = e->pos();
    update();
}

void ImageView::mouseReleaseEvent(QMouseEvent *e) {
    if (!dragging_) return;
    dragging_ = false;
    setCursor(Qt::OpenHandCursor);
    QRect r = drawRect();
    if (!moved_) {
        double u, v;
        if (toImageUV(e->pos(), u, v)) emit picked(u, v, e->modifiers());
        dragOffset_ = QPoint(0, 0);
        update();
        return;
    }
    if (r.width() > 0 && r.height() > 0) {
        double dx = double(dragOffset_.x()) / r.width();
        double dy = double(dragOffset_.y()) / r.height();
        // 絵はそのまま残しておく。計算が終わったら差し替わる
        emit panned(dx, dy);
    }
}

void ImageView::wheelEvent(QWheelEvent *e) {
    if (img_.isNull()) return;
    int dy = e->angleDelta().y();
    if (dy == 0) return;
    // タッチパッドは細かく来るのでためてから送る
    wheelAcc_ += dy;
    if (std::abs(wheelAcc_) < 40) { e->accept(); return; }
    double notches = double(wheelAcc_) / 120.0;
    wheelAcc_ = 0;
    double factor = std::pow(1.25, notches);
    double u = 0.5, v = 0.5;
    toImageUV(e->position().toPoint(), u, v);
    emit zoomed(factor, u, v);
    e->accept();
}

void ImageView::resizeEvent(QResizeEvent *e) {
    QWidget::resizeEvent(e);
    emit sizeChanged(width(), height());
}
