#include "FavoriteButton.h"

#include <QEvent>
#include <QPainter>
#include <QPainterPath>
#include <cmath>

#include "TouchUI.h"
#include "Tr.h"

static int side() { return isTouchUI() ? 42 : 30; }   // ▼（InfoOverlay）と同じ大きさ

FavoriteButton::FavoriteButton(QWidget *host, int right) : QToolButton(host), right_(right) {
    setObjectName("favoriteButton");
    setCursor(Qt::PointingHandCursor);
    // 親（絵を出している部品）は指とマウスの動きを自分で受け取る。ここで止めて、絵が動かないようにする
    setAttribute(Qt::WA_NoMousePropagation, true);
    host->installEventFilter(this);
    trWatch(this, [this] {
        setText(TQ("お気に入りに追加"));
        setToolTip(TQ("お気に入りに追加") + (isTouchUI() ? QString() : QString("  (Ctrl+D)")));
        place();
    });
}

void FavoriteButton::place() {
    const int W = parentWidget()->width(), h = side();
    wide_ = !isTouchUI() && W >= 560;
    resize(wide_ ? h + fontMetrics().horizontalAdvance(text()) + 8 : h, h);
    move(W - 8 - right_ - width(), 8);
    raise();
}

bool FavoriteButton::eventFilter(QObject *o, QEvent *e) {
    if (o == parent() && (e->type() == QEvent::Resize || e->type() == QEvent::Show)) place();
    return QToolButton::eventFilter(o, e);
}

void FavoriteButton::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(isDown() ? QColor(0, 110, 230, 230) : QColor(0, 0, 0, underMouse() ? 200 : 150));
    p.drawRoundedRect(rect(), 7, 7);
    // ☆ は書体によって形も位置も変わるので、自分で描く
    const double h = height(), R = h * 0.29;
    QPainterPath star;
    for (int i = 0; i < 10; i++) {
        const double a = -M_PI / 2 + i * M_PI / 5, r = i % 2 ? R * 0.45 : R;
        const QPointF q(h / 2 + r * std::cos(a), h / 2 + r * 0.06 + r * std::sin(a));
        i ? star.lineTo(q) : star.moveTo(q);
    }
    star.closeSubpath();
    p.setPen(QPen(Qt::white, std::max(1.3, h * 0.045), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    p.drawPath(star);
    if (wide_) p.drawText(QRectF(h - 2, 0, width() - h, h), Qt::AlignVCenter | Qt::AlignLeft, text());
}
