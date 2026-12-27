#include "DrawerLayout.h"

#include <QHBoxLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QSplitter>
#include <QTimer>

#include "TouchUI.h"
#include "Tr.h"

// ------------------------------------------------------------------ 幕
DrawerScrim::DrawerScrim(QWidget *parent) : QWidget(parent) {
    setCursor(Qt::ArrowCursor);
}

void DrawerScrim::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.fillRect(rect(), QColor(0, 0, 0, 115));
}

void DrawerScrim::mousePressEvent(QMouseEvent *e) {
    e->accept();
    emit tapped();
}

/// 横線 3 本の印。文字の ☰ は書体に入っていないことがある（Android では □ になる）ので、自分で描く
static QIcon barsIcon() {
    QPixmap px(80, 80);
    px.fill(Qt::transparent);
    QPainter p(&px);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(Qt::white);
    for (int y : {17, 36, 55}) p.drawRoundedRect(QRectF(12, y, 56, 8), 3, 3);
    return QIcon(px);
}

// ------------------------------------------------------------------ 本体
DrawerLayout::DrawerLayout(QWidget *panel, QWidget *content,
                           int panelWidth, int contentMinWidth, QWidget *parent)
    : QWidget(parent), panel_(panel), content_(content),
      panelWidth_(panelWidth), contentMinWidth_(contentMinWidth) {

    // パネルの最小幅で窓の縮められる幅が決まってしまわないようにする。
    // 幅は分割器の持ち分で決め、足りないときは中を横にずらせばよい
    panel_->setMinimumWidth(0);

    splitter_ = new QSplitter(Qt::Horizontal, this);
    splitter_->addWidget(panel_);
    splitter_->addWidget(content_);
    splitter_->setStretchFactor(0, 0);
    splitter_->setStretchFactor(1, 1);
    splitter_->setCollapsible(0, false);
    splitter_->setSizes({panelWidth_, 900});

    auto *root = new QHBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->addWidget(splitter_);

    // 引き出しの後ろに敷く幕。狭いときだけ出す
    scrim_ = new DrawerScrim(this);
    scrim_->hide();
    connect(scrim_, &DrawerScrim::tapped, this, [this] { setOpen(false); });

    // 出し入れのボタン。引き出しより手前に出したいので、この widget の子にする
    button_ = new QToolButton(this);
    button_->setIcon(barsIcon());
    button_->setIconSize(QSize(20, 20));
    button_->setCursor(Qt::PointingHandCursor);
    button_->setFixedSize(isTouchUI() ? QSize(42, 42) : QSize(30, 30));
    button_->setStyleSheet(
        "QToolButton { background: rgba(0,0,0,150); color: white; border: none;"
        " border-radius: 7px; font-size: 16px; }"
        "QToolButton:hover { background: rgba(0,0,0,200); }");
    trWatch(button_, [this] { button_->setToolTip(TQ("設定パネルの表示・非表示")); });
    connect(button_, &QToolButton::clicked, this, [this] { setOpen(!open_); });

    applyLayout();
    QTimer::singleShot(0, this, [this] { positionButton(); });
}

void DrawerLayout::setCompact(bool on) {
    if (compact_ == on) return;
    compact_ = on;
    // 広いときは出しておく、狭いときは絵を広く使う
    open_ = !on;
    applyLayout();
    emit openChanged(open_);
}

void DrawerLayout::setOpen(bool on) {
    if (open_ == on) return;
    open_ = on;
    applyLayout();
    emit openChanged(open_);
}

void DrawerLayout::applyLayout() {
    if (compact_) {
        // 引き出し式：パネルは分割器から外して、絵の上に重ねる。
        // こうすると絵の大きさが変わらないので、開け閉めのたびに描き直さずに済む
        if (panel_->parent() != this) {
            panel_->setParent(this);
        }
        panel_->setVisible(open_);
        scrim_->setVisible(open_);
        if (open_) {
            placeOverlay();
            scrim_->raise();
            panel_->raise();
        }
    } else {
        scrim_->hide();
        if (splitter_->indexOf(panel_) < 0) {
            splitter_->insertWidget(0, panel_);
            splitter_->setCollapsible(0, false);
        }
        panel_->setVisible(open_);
        if (open_) splitter_->setSizes({panelWidth_, qMax(contentMinWidth_, width() - panelWidth_)});
    }
    positionButton();
}

/// ボタンは「いま絵が見えている側」の左上に置く。
/// 引き出しを開けているときは、絵が少しだけ見えている帯の上に出す
void DrawerLayout::positionButton() {
    int x = 8, y = 8;
    if (compact_) {
        if (open_) x = panel_->width() + 9;
    } else {
        QPoint p = content_->mapTo(this, QPoint(0, 0));
        x = p.x() + 8;
        y = p.y() + 8;
    }
    button_->move(x, y);
    button_->raise();
}

void DrawerLayout::placeOverlay() {
    if (!compact_ || !open_) return;
    // 絵が少しだけ見えるように、右に余白を残す
    int w = qMin(panelWidth_, qMax(240, width() - (isTouchUI() ? 58 : 48)));
    scrim_->setGeometry(0, 0, width(), height());
    panel_->setGeometry(0, 0, w, height());
}

void DrawerLayout::resizeEvent(QResizeEvent *e) {
    QWidget::resizeEvent(e);
    placeOverlay();
    positionButton();
}
