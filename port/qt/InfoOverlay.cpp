#include "InfoOverlay.h"

#include <QEvent>
#include <QLabel>
#include <QSettings>
#include <QToolButton>

#include "TouchUI.h"
#include "Tr.h"

static const char *kKey = "showsCanvasInfo";

InfoOverlay::InfoOverlay(QWidget *host) : QObject(host), host_(host) {
    QSettings st;
    chosen_ = st.contains(kKey);
    open_ = chosen_ ? st.value(kKey).toBool() : true;

    label_ = new QLabel(host);
    label_->setTextFormat(Qt::RichText);
    label_->setWordWrap(true);
    label_->setStyleSheet("QLabel { background: rgba(0,0,0,140); color: white;"
                          " border-radius: 6px; padding: 5px 7px; font-size: 11px; }");
    // 情報の上からでも絵を動かせるように、触っても素通しにする
    label_->setAttribute(Qt::WA_TransparentForMouseEvents, true);

    percent_ = new QLabel(host);
    percent_->setStyleSheet("QLabel { background: rgba(0,0,0,140); color: white;"
                            " border-radius: 5px; padding: 3px 6px; font-size: 11px; }");
    percent_->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    percent_->hide();

    button_ = new QToolButton(host);
    button_->setCursor(Qt::PointingHandCursor);
    button_->setFixedSize(isTouchUI() ? QSize(42, 42) : QSize(30, 30));
    // 親（絵を出している部品）は指の動きを自分で受け取る。ここで止めないと、
    // ボタンを押したつもりの指も親に取られて、押せなくなる
    button_->setAttribute(Qt::WA_NoMousePropagation, true);
    button_->setStyleSheet(
        "QToolButton { background: rgba(0,0,0,150); color: white; border: none;"
        " border-radius: 7px; font-size: 13px; }"
        "QToolButton:hover { background: rgba(0,0,0,200); }");
    trWatch(button_, [this] { button_->setToolTip(TQ("情報の表示・非表示")); });
    connect(button_, &QToolButton::clicked, this, [this] {
        chosen_ = true;
        setOpen(!open_);
        QSettings().setValue(kKey, open_);
    });

    host->installEventFilter(this);
    trWatch(this, [this] { refresh(); });
}

void InfoOverlay::setCompact(bool on) {
    compact_ = on;
    if (!chosen_) open_ = !on;
    refresh();
}

void InfoOverlay::setOpen(bool on) {
    open_ = on;
    refresh();
}

void InfoOverlay::setStatus(const QString &s) { status_ = s; refresh(); }
void InfoOverlay::setRegion(const QString &s) { region_ = s; refresh(); }
void InfoOverlay::setMethod(const QString &s) { method_ = s; refresh(); }

void InfoOverlay::setProgress(double p) {
    percent_->setVisible(p >= 0);
    if (p < 0) return;
    percent_->setText(QString::number(int(p * 100)) + "%");
    percent_->adjustSize();
    placePercent();
}

void InfoOverlay::placePercent() {
    const QWidget *right = neighbor_ ? neighbor_ : button_;
    percent_->move(right->x() - 6 - percent_->width(), button_->y() + (button_->height() - percent_->height()) / 2);
}

void InfoOverlay::refresh() {
    button_->setText(QString::fromUtf8(open_ ? "\xe2\x96\xb2" : "\xe2\x96\xbc"));   // ▲ / ▼
    QStringList rows;
    if (!status_.isEmpty()) rows << "<span style='color:#ffd84a'>" + status_.toHtmlEscaped() + "</span>";
    if (!region_.isEmpty()) rows << region_.toHtmlEscaped().replace("\n", "<br>");
    if (!method_.isEmpty())
        rows << "<span style='color:#5fe0ff'>" + (TQ("計算方式: ") + method_).toHtmlEscaped() + "</span>";
    label_->setText(rows.join("<br>"));
    label_->setVisible(open_ && !rows.isEmpty());
    place();
}

void InfoOverlay::place() {
    const int m = 8, W = host_->width();
    button_->move(W - m - button_->width(), m);
    // 文が短いときは縮め、長いときは折り返す
    int limit = qMax(120, qMin(compact_ ? 300 : 480, W - 2 * m));
    label_->setMaximumWidth(limit);
    label_->setWordWrap(false);
    int w = qMin(limit, label_->sizeHint().width());
    label_->setWordWrap(true);
    label_->resize(w, label_->heightForWidth(w));
    label_->move(W - m - w, m + button_->height() + 6);
    placePercent();
    label_->raise();
    button_->raise();
}

bool InfoOverlay::eventFilter(QObject *o, QEvent *e) {
    if (o == host_ && (e->type() == QEvent::Resize || e->type() == QEvent::Show)) place();
    return QObject::eventFilter(o, e);
}
