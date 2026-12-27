#include "ImageView.h"

#include <QMouseEvent>
#include <QNativeGestureEvent>
#include <QPainter>
#include <QResizeEvent>
#include <QTouchEvent>
#include <QWheelEvent>
#include <cmath>
#include <vector>

ImageView::ImageView(QWidget *parent) : QWidget(parent) {
    setMinimumSize(240, 180);
    setCursor(Qt::OpenHandCursor);
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_OpaquePaintEvent, true);
    // 指の動きを自分で受け取る（受け取らないと、マウスに直されて 1 本分しか届かない）
    setAttribute(Qt::WA_AcceptTouchEvents, true);

    hold_.setSingleShot(true);
    hold_.setInterval(450);
    connect(&hold_, &QTimer::timeout, this, [this] {
        if (fingers_ != 1 || touchMoved_ || local_) return;
        holdFired_ = true;
        QPointF uv = toUV(startPos_);
        // 長押しは Alt + クリックと同じ
        emit picked(uv.x(), uv.y(), Qt::AltModifier);
    });
}

// ------------------------------------------------------------------ 絵
void ImageView::setImage(const QImage &img) {
    img_ = img;
    held_ = QTransform();
    update();
}

void ImageView::setKind(Kind k) {
    if (kind_ == k) return;
    kind_ = k;
    live_ = held_ = QTransform();
    update();
}

void ImageView::resetLocalZoom() {
    localView_ = QTransform();
    update();
}

/// 絵を置く場所。縦横比を保って収める
QRectF ImageView::drawRect() const {
    if (img_.isNull()) return QRectF();
    double iw = img_.width(), ih = img_.height(), vw = width(), vh = height();
    // 画素数の丸めで 1 点だけ余るようなときは、全面に描く
    if (std::fabs((iw / ih) / (vw / vh) - 1.0) < 0.01) return QRectF(rect());
    double s = std::min(vw / iw, vh / ih);
    return QRectF((vw - iw * s) / 2, (vh - ih * s) / 2, iw * s, ih * s);
}

QPointF ImageView::toUV(const QPointF &p) const {
    QRectF r = drawRect();
    if (r.width() <= 0 || r.height() <= 0) return QPointF(0.5, 0.5);
    return QPointF((p.x() - r.x()) / r.width(), (p.y() - r.y()) / r.height());
}

void ImageView::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.fillRect(rect(), QColor(24, 24, 26));
    if (img_.isNull()) return;
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    p.setTransform(localView_ * held_ * live_, true);
    p.drawImage(drawRect(), img_);
}

void ImageView::resizeEvent(QResizeEvent *e) {
    QWidget::resizeEvent(e);
    clampLocal();
    emit sizeChanged(width(), height());
}

// ------------------------------------------------------------------ 動かす
QTransform ImageView::scaling(double k, const QPointF &c) {
    return QTransform(k, 0, 0, k, c.x() * (1 - k), c.y() * (1 - k));
}

void ImageView::commit(const QPointF &grip) {
    if (live_.isIdentity() || img_.isNull()) { live_ = QTransform(); return; }
    const double factor = live_.m11();
    const QPointF from = toUV(live_.inverted().map(grip)), to = toUV(grip);
    const QPointF onImage = toUV((held_ * live_).inverted().map(grip));
    if (local_) {
        localView_ = localView_ * live_;
        live_ = QTransform();
        clampLocal();
        update();
        return;
    }
    held_ = held_ * live_;
    live_ = QTransform();
    update();
    emit moved(from, to, factor, onImage);
}

void ImageView::zoomAt(const QPointF &p, double factor) {
    if (img_.isNull()) return;
    if (kind_ == Kind::Space) { emit dollied(1 / factor, false); return; }
    live_ = scaling(factor, p);
    commit(p);
}

/// 手元の拡大は 1〜8 倍。絵が画面の外へ行ってしまわないようにする
void ImageView::clampLocal() {
    if (!local_) return;
    double k = localView_.m11();
    if (k <= 1.001) { localView_ = QTransform(); return; }
    if (k > 8) {
        QPointF c(width() / 2.0, height() / 2.0);
        localView_ = localView_ * scaling(8 / k, c);
        k = 8;
    }
    double tx = std::min(0.0, std::max(width() * (1 - k), localView_.dx()));
    double ty = std::min(0.0, std::max(height() * (1 - k), localView_.dy()));
    localView_ = QTransform(k, 0, 0, k, tx, ty);
}

// ------------------------------------------------------------------ マウス
void ImageView::mousePressEvent(QMouseEvent *e) {
    const bool threeD = kind_ != Kind::Plane;
    if (e->button() != Qt::LeftButton && !(threeD && e->button() == Qt::RightButton)) return;
    dragging_ = true;
    moved_ = false;
    pressPos_ = lastPos_ = e->pos();
    panDrag_ = threeD && (e->button() == Qt::RightButton || (e->modifiers() & Qt::ShiftModifier));
    setCursor(Qt::ClosedHandCursor);
}

/// 立体：絵を動かすのではなく、動いた割合を伝える
void ImageView::shiftBy(const QPointF &d) {
    emit panned(d.x() / std::max(1, width()), d.y() / std::max(1, height()));
}

void ImageView::mouseMoveEvent(QMouseEvent *e) {
    if (!dragging_) return;
    QPointF d = QPointF(e->pos()) - pressPos_;
    if (!moved_ && (std::fabs(d.x()) > 2 || std::fabs(d.y()) > 2)) {
        moved_ = true;
        if (panDrag_ && kind_ == Kind::Space) {
            QPointF uv = toUV(pressPos_);
            emit grabbed(uv.x(), uv.y());
        }
    }
    if (!moved_) return;
    if (kind_ != Kind::Plane && !(panDrag_ && kind_ == Kind::Relief)) {
        QPointF s = QPointF(e->pos()) - lastPos_;
        lastPos_ = e->pos();
        if (panDrag_) shiftBy(s);
        else emit orbit(s.x(), s.y());
        return;
    }
    live_ = QTransform::fromTranslate(d.x(), d.y());
    update();
}

void ImageView::mouseReleaseEvent(QMouseEvent *e) {
    if (!dragging_) return;
    dragging_ = false;
    setCursor(Qt::OpenHandCursor);
    if (moved_) { commit(e->pos()); return; }
    if (img_.isNull()) return;
    if (e->button() == Qt::RightButton) { emit zoomedOut(); return; }
    QPointF uv = toUV(e->pos());
    emit picked(uv.x(), uv.y(), e->modifiers());
}

void ImageView::mouseDoubleClickEvent(QMouseEvent *e) {
    if (e->button() != Qt::LeftButton || (e->modifiers() & Qt::AltModifier) || kind_ == Kind::Space) return;
    if (local_ && localView_.m11() > 1.01) resetLocalZoom();
    else zoomAt(e->pos(), 2.0);
}

void ImageView::wheelEvent(QWheelEvent *e) {
    if (img_.isNull()) return;
    int dy = e->angleDelta().y();
    if (dy == 0) return;
    // タッチパッドは細かく来るのでためてから送る
    wheelAcc_ += dy;
    e->accept();
    if (std::abs(wheelAcc_) < 40) return;
    double notches = double(wheelAcc_) / 120.0;
    wheelAcc_ = 0;
    zoomAt(e->position(), std::pow(1.25, notches));
}

// ------------------------------------------------------------------ 指
bool ImageView::event(QEvent *e) {
    switch (e->type()) {
    case QEvent::TouchBegin:
    case QEvent::TouchUpdate:
    case QEvent::TouchEnd:
        if (touch(static_cast<QTouchEvent *>(e))) return true;
        break;
    case QEvent::TouchCancel:
        endTouch(true);
        e->accept();
        return true;
    case QEvent::NativeGesture: {
        // ノート PC のタッチパッドでつまむ
        auto *g = static_cast<QNativeGestureEvent *>(e);
        if (g->gestureType() == Qt::ZoomNativeGesture) {
            zoomAt(mapFromGlobal(QCursor::pos()), std::max(0.2, 1.0 + g->value()));
            return true;
        }
        break;
    }
    default: break;
    }
    return QWidget::event(e);
}

bool ImageView::touch(QTouchEvent *e) {
    std::vector<QPointF> pts;
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    if (e->device() && e->device()->type() != QInputDevice::DeviceType::TouchScreen) return false;
    for (const QEventPoint &p : e->points())
        if (p.state() != QEventPoint::State::Released) pts.push_back(p.position());
#else
    if (e->device() && e->device()->type() != QTouchDevice::TouchScreen) return false;
    for (const QTouchEvent::TouchPoint &p : e->touchPoints())
        if (p.state() != Qt::TouchPointReleased) pts.push_back(p.pos());
#endif
    e->accept();

    if (e->type() == QEvent::TouchBegin) {
        live_ = QTransform();
        fingers_ = maxFingers_ = 0;
        touchMoved_ = holdFired_ = grabbed_ = false;
        touchTime_.start();
        if (!pts.empty()) { startPos_ = pts[0]; hold_.start(); }
    }
    if (pts.empty()) { endTouch(false); return true; }

    // 指の間の点と、指の開き
    QPointF c(0, 0);
    for (const QPointF &p : pts) c += p;
    c /= double(pts.size());
    double spread = 0;
    for (const QPointF &p : pts) spread += std::hypot(p.x() - c.x(), p.y() - c.y());
    spread /= double(pts.size());

    const int n = int(pts.size());
    if (n != fingers_) {
        // 指が増えた・減った。中心が飛ぶので、ここを新しい基準にする（絵は動かさない）
        fingers_ = n;
        maxFingers_ = std::max(maxFingers_, n);
        if (n > 1) hold_.stop();
        grip_ = c;
        spread_ = spread;
        if (!touchMoved_) startPos_ = c;
        return true;
    }

    const double k = (n > 1 && spread_ > 4 && spread > 4) ? spread / spread_ : 1.0;
    if (!touchMoved_) {
        // 触れただけで動いてしまわないように、少しだけ遊びを持たせる
        if (std::hypot(c.x() - startPos_.x(), c.y() - startPos_.y()) < 8 && std::fabs(std::log(k)) < 0.04) return true;
        touchMoved_ = true;
        hold_.stop();
    }
    if (holdFired_) return true;

    if (kind_ != Kind::Plane && n == 1) {
        // 向きを変える。2 本指のあとに片方だけ残ったときは、向きが変わらないようにする
        if (maxFingers_ == 1) emit orbit(c.x() - grip_.x(), c.y() - grip_.y());
        grip_ = c;
        return true;
    }
    if (kind_ == Kind::Space) {
        if (!grabbed_) {
            QPointF uv = toUV(grip_);
            grabbed_ = true;
            emit grabbed(uv.x(), uv.y());
        }
        shiftBy(c - grip_);
        if (k != 1.0) emit dollied(1 / k, true);
        grip_ = c;
        spread_ = spread;
        return true;
    }

    live_ = live_ * QTransform::fromTranslate(c.x() - grip_.x(), c.y() - grip_.y());
    if (k != 1.0) {
        double kk = std::min(200.0, std::max(0.02, live_.m11() * k)) / live_.m11();
        live_ = live_ * scaling(kk, c);
    }
    grip_ = c;
    spread_ = spread;
    update();
    return true;
}

void ImageView::endTouch(bool cancelled) {
    hold_.stop();
    const int used = maxFingers_;
    fingers_ = maxFingers_ = 0;
    if (cancelled || holdFired_) {
        live_ = QTransform();
        update();
        return;
    }
    if (touchMoved_) { commit(grip_); return; }
    if (used == 0 || touchTime_.elapsed() > 400) return;

    // たたいた
    if (used >= 2) {
        if (kind_ != Kind::Plane) return;     // iPhone 版と同じく、高低差・立体では何もしない
        if (local_) resetLocalZoom();
        else zoomAt(startPos_, 0.5);
        return;
    }
    if (lastTap_.isValid() && lastTap_.elapsed() < 350 &&
        std::hypot(startPos_.x() - lastTapPos_.x(), startPos_.y() - lastTapPos_.y()) < 40) {
        lastTap_.invalidate();
        if (kind_ == Kind::Space) return;
        if (local_ && localView_.m11() > 1.01) resetLocalZoom();
        else zoomAt(startPos_, local_ ? 2.5 : 2.0);
        return;
    }
    lastTap_.start();
    lastTapPos_ = startPos_;
}
