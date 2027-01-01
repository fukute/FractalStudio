#include "TouchUI.h"

#include <QAbstractItemView>
#include <QAbstractScrollArea>
#include <QAbstractSpinBox>
#include <QApplication>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFile>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QScreen>
#include <QScrollBar>
#include <QScrollPrepareEvent>
#include <QScroller>
#include <QSlider>
#include <QStyleOption>
#include <QVBoxLayout>

#include "Tr.h"

#include <algorithm>

bool isTouchUI() {
#ifdef Q_OS_ANDROID
    return true;
#else
    static const bool on = qEnvironmentVariableIntValue("FSX_TOUCH") != 0;
    return on;
#endif
}

// ------------------------------------------------------------------ 部品の大きさ
TouchStyle::TouchStyle() : QProxyStyle("Fusion") {}

int TouchStyle::pixelMetric(PixelMetric m, const QStyleOption *o, const QWidget *w) const {
    switch (m) {
    case PM_SliderThickness:
    case PM_SliderControlThickness: return 30;
    case PM_SliderLength: return 26;
    case PM_IndicatorWidth:
    case PM_IndicatorHeight:
    case PM_ExclusiveIndicatorWidth:
    case PM_ExclusiveIndicatorHeight: return 22;
    case PM_CheckBoxLabelSpacing: return 10;
    case PM_ScrollBarExtent: return 6;          // なぞって動かすので、位置の目安だけでよい
    case PM_SplitterWidth: return 0;
    default: return QProxyStyle::pixelMetric(m, o, w);
    }
}

int TouchStyle::styleHint(StyleHint h, const QStyleOption *o, const QWidget *w, QStyleHintReturn *r) const {
    // 選択肢が画面いっぱいに広がらず、なぞって選べる一覧で出るようにする
    if (h == SH_ComboBox_Popup) return 0;
    // スライダは、触った所へ直接動く
    if (h == SH_Slider_AbsoluteSetButtons) return Qt::LeftButton;
    return QProxyStyle::styleHint(h, o, w, r);
}

void TouchStyle::polish(QWidget *w) {
    QProxyStyle::polish(w);
    // 数値欄の小さな ▲▼ は指では押せないので出さない。数字を押すとキーボードが開く
    if (auto *s = qobject_cast<QAbstractSpinBox *>(w)) s->setButtonSymbols(QAbstractSpinBox::NoButtons);
}

void TouchStyle::drawComplexControl(ComplexControl c, const QStyleOptionComplex *o, QPainter *p, const QWidget *w) const {
    auto *s = c == CC_ScrollBar ? qstyleoption_cast<const QStyleOptionSlider *>(o) : nullptr;
    if (!s) {
        QProxyStyle::drawComplexControl(c, o, p, w);
        return;
    }
    // 位置の目安だけの細い帯
    p->fillRect(s->rect, s->palette.window());
    const bool vert = s->orientation == Qt::Vertical;
    const double len = vert ? s->rect.height() : s->rect.width();
    const double total = double(s->maximum) - s->minimum + s->pageStep;
    if (total <= 0 || s->maximum <= s->minimum) return;
    const double k = std::max(24.0, len * s->pageStep / total);
    const double pos = (len - k) * (double(s->sliderPosition) - s->minimum) / (double(s->maximum) - s->minimum);
    QRectF r = vert ? QRectF(s->rect.x() + 1, s->rect.y() + pos, s->rect.width() - 2, k)
                    : QRectF(s->rect.x() + pos, s->rect.y() + 1, k, s->rect.height() - 2);
    QColor col = s->palette.color(QPalette::WindowText);
    col.setAlpha(110);
    p->save();
    p->setRenderHint(QPainter::Antialiasing);
    p->setPen(Qt::NoPen);
    p->setBrush(col);
    p->drawRoundedRect(r, 2, 2);
    p->restore();
}

QSize TouchStyle::sizeFromContents(ContentsType t, const QStyleOption *o, const QSize &s, const QWidget *w) const {
    QSize r = QProxyStyle::sizeFromContents(t, o, s, w);
    int h = 0;
    switch (t) {
    case CT_PushButton:
    case CT_ComboBox:
    case CT_LineEdit:
    case CT_SpinBox: h = 38; break;
    case CT_CheckBox:
    case CT_RadioButton: h = 36; break;
    case CT_TabBarTab: h = 42; break;
    case CT_ItemViewItem: h = 40; break;
    case CT_MenuItem: {
        auto *mi = qstyleoption_cast<const QStyleOptionMenuItem *>(o);
        h = (mi && mi->menuItemType == QStyleOptionMenuItem::Separator) ? 0 : 44;
        break;
    }
    default: break;
    }
    if (h > r.height()) r.setHeight(h);
    return r;
}

void setupTouchApp() {
    if (!isTouchUI()) return;
    QApplication::setStyle(new TouchStyle);
    // 電話の配色は部品ごとに少しずつ違う指定が来るので、このアプリの見た目にそろえる
    // （端末が暗い配色のときは暗い配色になる）
    QApplication::setPalette(QApplication::style()->standardPalette());
    // 何も指定しないと Qt は 19 ドットほどの文字を使い、引き出しに収まらない。
    // Android の本文と同じ 14 にする（部品ごとの指定も、これで消える）
    if (QScreen *sc = QGuiApplication::primaryScreen()) {
        QFont f = QApplication::font();
        f.setPointSizeF(14.0 * 72.0 / sc->logicalDotsPerInch());
        QApplication::setFont(f);
    }
    // 続けてなぞると、2 回目の触れ始めが「ダブルクリック」として届くことがあり、
    // 画面が動かずにスライダの値だけが変わってしまう。ダブルクリックを使わないことにして防ぐ
    // （絵のダブルタップは ImageView、一覧の 2 回押しは LibraryPane が自分で見分ける）
    QApplication::setDoubleClickInterval(0);
}

QLayout *buttonRow(const std::vector<QWidget *> &buttons) {
    if (!isTouchUI()) {
        auto *row = new QHBoxLayout;
        for (QWidget *b : buttons) row->addWidget(b);
        row->addStretch(1);
        return row;
    }
    auto *grid = new QGridLayout;
    grid->setSpacing(6);
    for (size_t i = 0; i < buttons.size(); i++) {
        const bool alone = i + 1 == buttons.size() && i % 2 == 0;
        grid->addWidget(buttons[i], int(i / 2), int(i % 2), 1, alone ? 2 : 1);
    }
    return grid;
}

// ------------------------------------------------------------------ なぞって動かす
namespace {
/// なぞり始めてよいかの問い合わせ（ScrollPrepare）に、Qt の代わりに答える。
///
/// Qt の既定では、スライダの上から始めると画面が動かず、縦になぞっただけで値が
/// 変わってしまう。設定の引き出しは大半がスライダなので、ここでは始めてよいことにする
/// （横になぞったときはスライダに渡るので、値は横の動きで変えられる）。
/// 逆に、中に入れ子の一覧があって動かせるときは、そちらに譲る。
class ScrollStart : public QObject {
public:
    explicit ScrollStart(QAbstractScrollArea *a) : QObject(a), area_(a) { a->viewport()->installEventFilter(this); }

protected:
    bool eventFilter(QObject *o, QEvent *e) override {
        if (e->type() != QEvent::ScrollPrepare || o != area_->viewport()) return false;   // 種類を先に見る（消える途中の area_ には触れない）
        auto *se = static_cast<QScrollPrepareEvent *>(e);
        for (QWidget *w = area_->viewport()->childAt(se->startPos().toPoint()); w && w != area_->viewport();
             w = w->parentWidget()) {
            auto *in = qobject_cast<QAbstractScrollArea *>(w);
            if (in && in->verticalScrollBar()->maximum() > in->verticalScrollBar()->minimum()) {
                se->ignore();
                return true;
            }
        }
        const QScrollBar *h = area_->horizontalScrollBar(), *v = area_->verticalScrollBar();
        se->setViewportSize(QSizeF(area_->viewport()->size()));
        se->setContentPosRange(QRectF(0, 0, 0, v->maximum()));
        se->setContentPos(QPointF(h->value(), v->value()));
        se->accept();
        return true;
    }

private:
    QAbstractScrollArea *area_;
};
}  // namespace

void enableFingerScroll(QAbstractScrollArea *area) {
    if (!isTouchUI() || !area) return;
    area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    if (auto *v = qobject_cast<QAbstractItemView *>(area)) v->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    new ScrollStart(area);
    // 指の動きは「左ボタンのマウス」として届く。こちらを使うと、なぞり始めた所に
    // スライダがあっても、縦に動かしたときは画面が動き、横に動かしたときはスライダが動く
    QScroller::grabGesture(area->viewport(), QScroller::LeftMouseButtonGesture);
    QScrollerProperties p = QScroller::scroller(area->viewport())->scrollerProperties();
    p.setScrollMetric(QScrollerProperties::HorizontalOvershootPolicy, QScrollerProperties::OvershootAlwaysOff);
    p.setScrollMetric(QScrollerProperties::VerticalOvershootPolicy, QScrollerProperties::OvershootAlwaysOff);
    p.setScrollMetric(QScrollerProperties::DragStartDistance, 0.0015);
    QScroller::scroller(area->viewport())->setScrollerProperties(p);
}

void enableFingerScroll(QComboBox *box) {
    if (!isTouchUI() || !box) return;
    enableFingerScroll(box->view());
}

// ------------------------------------------------------------------ ファイル
bool writePNG(const QImage &img, const QString &path) {
    if (img.isNull()) return false;
    // 場所の名前に .png が付いていないことがあるので（content://…）、形式は自分で指定する
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
    f.resize(0);   // Android では、前の中身より短いときに後ろが残ることがある
    if (!img.save(&f, "PNG") || !f.flush()) return false;
    f.close();
    return f.error() == QFileDevice::NoError;     // 空きが足りないときは、ここまで来て分かることがある
}

void discardEmpty(const QString &path) {
    if (!path.contains("://")) return;
    QFile f(path);
    if (f.size() == 0) f.remove();
}

QString withSuffix(const QString &path, const QString &ext) {
    if (path.isEmpty() || path.contains("://") || path.endsWith("." + ext, Qt::CaseInsensitive)) return path;
    return path + "." + ext;
}

bool copyFileBytes(const QString &from, const QString &to) {
    QFile a(from), b(to);
    if (!a.open(QIODevice::ReadOnly)) return false;
    const QByteArray data = a.readAll();
    if (!b.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
    b.resize(0);
    if (b.write(data) != data.size() || !b.flush()) return false;
    b.close();
    return b.error() == QFileDevice::NoError;
}

// ------------------------------------------------------------------ 色えらび
SmallColorDialog::SmallColorDialog(const QColor &c, QWidget *parent) : QDialog(parent) {
    setWindowTitle(TQ("色を選ぶ"));
    auto *v = new QVBoxLayout(this);
    v->setSpacing(10);
    preview_ = new QWidget(this);
    preview_->setFixedHeight(64);
    preview_->setAutoFillBackground(true);
    v->addWidget(preview_);
    auto add = [&](const char *name, int hi, int value) {
        v->addWidget(new QLabel(TQ(name), this));
        auto *s = new QSlider(Qt::Horizontal, this);
        s->setRange(0, hi);
        s->setValue(value);
        connect(s, &QSlider::valueChanged, this, [this](int) { refresh(); });
        v->addWidget(s);
        return s;
    };
    h_ = add("色相", 359, qMax(0, c.hsvHue()));
    s_ = add("鮮やかさ", 255, c.hsvSaturation());
    v_ = add("明るさ", 255, c.value());
    v->addStretch(1);
    auto *b = new QDialogButtonBox(this);
    connect(b->addButton(TQ("決定"), QDialogButtonBox::AcceptRole), &QPushButton::clicked, this, &QDialog::accept);
    connect(b->addButton(TQ("やめる"), QDialogButtonBox::RejectRole), &QPushButton::clicked, this, &QDialog::reject);
    v->addWidget(b);
    if (parent) resize(qMin(340, parent->window()->width() - 24), sizeHint().height());
    refresh();
}

QColor SmallColorDialog::color() const { return QColor::fromHsv(h_->value(), s_->value(), v_->value()); }

void SmallColorDialog::refresh() {
    if (!h_ || !s_ || !v_) return;
    QPalette p = preview_->palette();
    p.setColor(QPalette::Window, color());
    preview_->setPalette(p);
}
