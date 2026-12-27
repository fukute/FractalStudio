#include "FormBuilder.h"

#include <QCheckBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPushButton>
#include <cmath>

#include "Controls.h"
#include "GradientBar.h"
#include "TouchUI.h"
#include "Tr.h"

FormBuilder::FormBuilder(QWidget *owner, QVBoxLayout *layout, std::function<void()> changed)
    : owner_(owner), v_(layout), changed_(std::move(changed)) {
    v_->setSpacing(4);
}

void FormBuilder::add(QWidget *w) { colorRow_ = nullptr; v_->addWidget(w); }

/// 使う人が値を変えた。見せる・隠すを直してから知らせる
void FormBuilder::touched() {
    if (loading_) return;
    for (auto &f : shows_) f();
    if (changed_) changed_();
}

ParamSlider *FormBuilder::slider(const char *ja, double lo, double hi, double *v, int decimals) {
    auto *s = new ParamSlider(ja, lo, hi, *v, decimals, owner_, true);
    QObject::connect(s, &ParamSlider::valueChanged, owner_, [this, v](double d) {
        if (loading_) return;
        *v = d;
        touched();
    });
    syncs_.push_back([s, v] { s->setValueQuiet(*v); });
    add(s);
    return s;
}

ParamSlider *FormBuilder::slider(const char *ja, int lo, int hi, int *v) {
    auto *s = new ParamSlider(ja, lo, hi, *v, 0, owner_, true);
    QObject::connect(s, &ParamSlider::valueChanged, owner_, [this, v](double d) {
        if (loading_) return;
        *v = int(std::lround(d));
        touched();
    });
    syncs_.push_back([s, v] { s->setValueQuiet(*v); });
    add(s);
    return s;
}

namespace {
/// 押すと隣の印が切り替わる、折り返せる文
class CheckLabel : public QLabel {
public:
    CheckLabel(QCheckBox *box, QWidget *parent) : QLabel(parent), box_(box) { setWordWrap(true); }

protected:
    void mousePressEvent(QMouseEvent *e) override { e->accept(); }
    void mouseReleaseEvent(QMouseEvent *e) override {
        if (rect().contains(e->pos())) box_->toggle();
    }

private:
    QCheckBox *box_;
};
}  // namespace

QWidget *FormBuilder::check(const char *ja, bool *v) {
    auto *row = new QWidget(owner_);
    auto *h = new QHBoxLayout(row);
    h->setContentsMargins(0, 1, 0, 1);
    h->setSpacing(4);
    auto *c = new QCheckBox(row);
    c->setChecked(*v);
    auto *lb = new CheckLabel(c, row);
    trSet(lb, ja);
    trWatch(c, [c, ja] { c->setAccessibleName(TQ(ja)); });
    h->addWidget(c);
    h->addWidget(lb, 1);
    QObject::connect(c, &QCheckBox::toggled, owner_, [this, v](bool on) {
        if (loading_) return;
        *v = on;
        touched();
    });
    syncs_.push_back([c, v] { c->setChecked(*v); });
    add(row);
    return row;
}

static QWidget *labelled(QWidget *owner, const char *ja, QWidget *field) {
    auto *box = new QWidget(owner);
    auto *l = new QVBoxLayout(box);
    l->setContentsMargins(0, 1, 0, 1);
    l->setSpacing(1);
    auto *lb = new QLabel(box);
    trSet(lb, ja);
    lb->setWordWrap(true);
    l->addWidget(lb);
    l->addWidget(field);
    return box;
}

static void narrow(QComboBox *c) {
    c->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    c->setMinimumContentsLength(4);
    c->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

ChoiceBox *FormBuilder::choice(const char *ja, const std::vector<const char *> &items,
                               std::function<int()> get, std::function<void(int)> set) {
    auto *c = new ChoiceBox(owner_);
    narrow(c);
    c->setChoices(items);
    c->setIndexQuiet(get());
    QObject::connect(c, &QComboBox::currentIndexChanged, owner_, [this, set](int i) {
        if (loading_ || i < 0) return;
        set(i);
        touched();
    });
    syncs_.push_back([c, get] { c->setIndexQuiet(get()); });
    add(ja && *ja ? labelled(owner_, ja, c) : c);
    return c;
}

ChoiceBox *FormBuilder::action(const char *ja, const std::vector<const char *> &items, std::function<void(int)> run) {
    auto *c = new ChoiceBox(owner_);
    narrow(c);
    std::vector<const char *> all{ja};
    all.insert(all.end(), items.begin(), items.end());
    c->setChoices(all);
    QObject::connect(c, &QComboBox::activated, owner_, [c, run](int i) {
        c->setIndexQuiet(0);          // 一覧は見出しに戻しておく（同じものをもう一度選べるように）
        if (i > 0) run(i - 1);
    });
    add(c);
    return c;
}

QWidget *FormBuilder::color(const char *ja, fsx::RGB *v) {
    if (!colorRow_ || (isTouchUI() && colorCount_ >= 2)) {
        auto *box = new QWidget(owner_);
        auto *row = new QHBoxLayout(box);
        row->setContentsMargins(0, 1, 0, 1);
        v_->addWidget(box);
        row->addStretch(1);
        colorRow_ = row;
        colorCount_ = 0;
    }
    colorCount_++;
    auto *cell = new QWidget(owner_);
    auto *cl = new QHBoxLayout(cell);
    cl->setContentsMargins(0, 0, 8, 0);
    auto *lb = new QLabel(cell);
    trSet(lb, ja);
    auto *sw = new ColorSwatch(cell);
    sw->setRGB(*v);
    cl->addWidget(lb);
    cl->addWidget(sw);
    QObject::connect(sw, &ColorSwatch::colorChanged, owner_, [this, v](const fsx::RGB &c) {
        if (loading_) return;
        *v = c;
        touched();
    });
    syncs_.push_back([sw, v] { sw->setRGB(*v); });
    colorRow_->insertWidget(colorRow_->count() - 1, cell);
    return cell;
}

QLabel *FormBuilder::heading(const char *ja) {
    auto *lb = new QLabel(owner_);
    trSet(lb, ja);
    QFont f = lb->font();
    f.setBold(true);
    lb->setFont(f);
    lb->setContentsMargins(0, 6, 0, 0);
    add(lb);
    return lb;
}

QLabel *FormBuilder::note(const char *ja) {
    auto *lb = new QLabel(owner_);
    trSet(lb, ja);
    lb->setWordWrap(true);
    lb->setStyleSheet("color: #888;");
    add(lb);
    return lb;
}

std::vector<QPushButton *> FormBuilder::buttons(const std::vector<std::pair<const char *, std::function<void()>>> &items) {
    std::vector<QPushButton *> out;
    std::vector<QWidget *> ws;
    for (const auto &it : items) {
        auto *b = new QPushButton(owner_);
        trSet(b, it.first);
        trTip(b, it.first);
        std::function<void()> run = it.second;
        QObject::connect(b, &QPushButton::clicked, owner_, [run] { run(); });
        out.push_back(b);
        ws.push_back(b);
    }
    colorRow_ = nullptr;
    // 長い名前のボタンは縦に並べる
    for (QWidget *w : ws) {
        w->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        v_->addWidget(w);
    }
    return out;
}

void FormBuilder::showWhen(QWidget *w, std::function<bool()> cond) {
    // choice() は見出しごと箱に入っているので、箱のほうを出し入れする
    QWidget *t = qobject_cast<QComboBox *>(w) && w->parentWidget() != owner_ ? w->parentWidget() : w;
    shows_.push_back([t, cond] { t->setVisible(cond()); });
    t->setVisible(cond());
}

void FormBuilder::sync() {
    loading_ = true;
    for (auto &f : syncs_) f();
    for (auto &f : shows_) f();
    loading_ = false;
}
