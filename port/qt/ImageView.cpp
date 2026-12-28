#include "ImageView.h"

#include <QKeyEvent>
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
    updateCursor();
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
    drag_ = Drag::None;
    live_ = held_ = QTransform();
    updateCursor();
    update();
}

void ImageView::setLocalZoom(bool on) {
    local_ = on;
    updateCursor();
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

    if (drag_ != Drag::Select || !moved_) return;
    // 囲んでいる範囲：点線の枠と、中心の十字
    p.resetTransform();
    const QRectF r = selection();
    const QPointF c = r.center();
    p.fillRect(r, QColor(255, 255, 255, 31));
    p.setBrush(Qt::NoBrush);
    // 明るい絵の上でも見えるように、下に暗い線を敷く
    p.setPen(QPen(QColor(0, 0, 0, 150), 1.5));
    p.drawRect(r);
    QPen dash(Qt::white, 1.5);
    dash.setDashPattern({4, 2.7});
    p.setPen(dash);
    p.drawRect(r);
    p.setPen(QPen(Qt::white, 1));
    p.drawLine(c - QPointF(6, 0), c + QPointF(6, 0));
    p.drawLine(c - QPointF(0, 6), c + QPointF(0, 6));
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

void ImageView::commit(const QPointF &grip, bool area) {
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
    if (area) emit areaSelected(from, to, factor, onImage);
    else emit moved(from, to, factor, onImage);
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
void ImageView::updateCursor() {
    const bool select = !local_ && kind_ != Kind::Space;
    setCursor(select ? Qt::CrossCursor : Qt::OpenHandCursor);
}

/// 囲んだ範囲。短いほうの辺を伸ばして、表示と同じ縦横比にする
QRectF ImageView::selection() const {
    const double aspect = double(height()) / std::max(1, width());
    double w = std::fabs(lastPos_.x() - pressPos_.x()), h = std::fabs(lastPos_.y() - pressPos_.y());
    if (h < w * aspect) h = w * aspect; else w = h / aspect;
    return QRectF(lastPos_.x() >= pressPos_.x() ? pressPos_.x() : pressPos_.x() - w,
                  lastPos_.y() >= pressPos_.y() ? pressPos_.y() : pressPos_.y() - h, w, h);
}

void ImageView::zoomToSelection() {
    const QRectF r = selection();
    const double part = r.width() / std::max(1, width());
    if (img_.isNull() || part < 0.0005) { update(); return; }
    if (kind_ == Kind::Space) {
        // 絵は動かさず、カメラを近づけて描き直してもらう
        const QPointF c = toUV(r.center());
        update();
        emit areaSelected(c, QPointF(0.5, 0.5), 1 / part, c);
        return;
    }
    // 高低差は奥行きがあるので、囲んだ範囲より少し広めに（macOS 版と同じ 1.5 倍）
    const double k = std::max(1.0, 1 / (kind_ == Kind::Relief ? part * 1.5 : part));
    const QPointF mid(width() / 2.0, height() / 2.0);
    live_ = QTransform::fromTranslate(mid.x() - r.center().x(), mid.y() - r.center().y()) * scaling(k, mid);
    commit(mid, true);
}

void ImageView::mousePressEvent(QMouseEvent *e) {
    if (drag_ != Drag::None) return;
    const bool left = e->button() == Qt::LeftButton;
    if (!left && (local_ || e->button() != Qt::RightButton)) return;
    const bool shift = e->modifiers() & Qt::ShiftModifier, ctrl = e->modifiers() & Qt::ControlModifier;
    if (local_ || !left) drag_ = Drag::Pan;
    else if (kind_ == Kind::Plane) drag_ = ctrl ? Drag::Pan : Drag::Select;
    else drag_ = ((kind_ == Kind::Relief) != shift) ? Drag::Select : Drag::Orbit;
    button_ = e->button();
    moved_ = false;
    pressPos_ = lastPos_ = e->pos();
    if (drag_ == Drag::Select) setCursor(Qt::CrossCursor);
    else setCursor(Qt::ClosedHandCursor);
}

/// 立体：絵を動かすのではなく、動いた割合を伝える
void ImageView::shiftBy(const QPointF &d) {
    emit panned(d.x() / std::max(1, width()), d.y() / std::max(1, height()));
}

void ImageView::mouseMoveEvent(QMouseEvent *e) {
    if (drag_ == Drag::None) return;
    const QPointF d = QPointF(e->pos()) - pressPos_;
    if (!moved_ && std::hypot(d.x(), d.y()) >= 4) {
        moved_ = true;
        if (drag_ == Drag::Pan && kind_ == Kind::Space) {
            QPointF uv = toUV(pressPos_);
            emit grabbed(uv.x(), uv.y());
        }
    }
    if (!moved_) return;
    const QPointF s = QPointF(e->pos()) - lastPos_;
    lastPos_ = e->pos();
    if (drag_ == Drag::Orbit) { emit orbit(s.x(), s.y()); return; }
    if (drag_ == Drag::Pan) {
        if (kind_ == Kind::Space) { shiftBy(s); return; }
        live_ = QTransform::fromTranslate(d.x(), d.y());
    }
    update();
}

void ImageView::mouseReleaseEvent(QMouseEvent *e) {
    if (drag_ == Drag::None || e->button() != button_) return;
    const Drag was = drag_;
    drag_ = Drag::None;
    updateCursor();
    if (moved_) {
        lastPos_ = e->pos();
        if (was == Drag::Select) zoomToSelection();
        else commit(e->pos());
        return;
    }
    if (img_.isNull()) return;
    if (kind_ == Kind::Plane && !local_ &&
        (button_ == Qt::RightButton || (e->modifiers() & Qt::ShiftModifier))) {
        zoomAt(e->pos(), 0.5);
        return;
    }
    if (button_ == Qt::RightButton) { emit zoomedOut(); return; }
    QPointF uv = toUV(e->pos());
    emit picked(uv.x(), uv.y(), e->modifiers());
}

/// esc：いまのドラッグ（範囲選択・移動・回転）を取り消す
void ImageView::keyPressEvent(QKeyEvent *e) {
    if (e->key() != Qt::Key_Escape || drag_ == Drag::None) { QWidget::keyPressEvent(e); return; }
    drag_ = Drag::None;
    live_ = QTransform();
    updateCursor();
    update();
    emit dragCancelled();
}

void ImageView::mouseDoubleClickEvent(QMouseEvent *e) {
    if (e->button() != Qt::LeftButton) {
        mousePressEvent(e);      // 右の速い連続クリックは、1 回ずつのクリックとして扱う
        return;
    }
    if (kind_ == Kind::Plane && !local_ && (e->modifiers() & Qt::ShiftModifier)) { zoomAt(e->pos(), 0.5); return; }
    if ((e->modifiers() & Qt::AltModifier) || kind_ == Kind::Space) return;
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
