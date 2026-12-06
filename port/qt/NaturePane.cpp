#include "NaturePane.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QFileInfo>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QSplitter>
#include <QVBoxLayout>
#include <cmath>
#include <random>

#include "GradientBar.h"
#include "Tr.h"
#include "fsx_l10n.h"

// ======================================================================
//  描画スレッド
// ======================================================================
void NatureWorker::run(const Request &r) {
    if (r.token && r.token->cancelled()) return;
    QElapsedTimer t;
    t.start();
    std::vector<uint32_t> px = fsx::renderNature(r.preset, r.values, r.palette,
                                                 r.width, r.height,
                                                 r.token ? &r.token->flag : nullptr);
    if (px.empty()) return;
    if (r.token && r.token->cancelled()) return;
    QImage img(reinterpret_cast<const uchar *>(px.data()), r.width, r.height, r.width * 4,
               QImage::Format_RGBX8888);
    img = img.copy();
    double sec = double(t.elapsed()) / 1000.0;
    std::string s = fsx::TF("プレビュー %d×%d  %.2f秒", r.width, r.height, sec);
    emit produced(r.serial, img, QString::fromUtf8(s.c_str()));
}

// ======================================================================
//  画面
// ======================================================================
NaturePane::NaturePane(QWidget *parent) : QWidget(parent) {
    view_ = new ImageView(this);

    auto *left = new QWidget(this);
    auto *lv = new QVBoxLayout(left);
    lv->setContentsMargins(0, 0, 0, 0);
    lv->setSpacing(2);
    lv->addWidget(view_, 1);
    auto *row = new QHBoxLayout;
    nameLabel_ = new QLabel(left);
    statusLabel_ = new QLabel(left);
    for (QLabel *l : {nameLabel_, statusLabel_}) {
        QFont f = l->font();
        f.setPointSizeF(f.pointSizeF() - 0.5);
        l->setFont(f);
        l->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    }
    row->addWidget(nameLabel_, 1);
    row->addWidget(statusLabel_);
    lv->addLayout(row);

    splitter_ = new QSplitter(Qt::Horizontal, this);
    splitter_->addWidget(left);
    splitter_->addWidget(buildPanel());
    splitter_->setStretchFactor(0, 1);
    splitter_->setSizes({820, 420});

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(4, 4, 4, 4);
    root->addWidget(splitter_);

    thread_ = new QThread(this);
    worker_ = new NatureWorker;
    worker_->moveToThread(thread_);
    connect(thread_, &QThread::finished, worker_, &QObject::deleteLater);
    connect(worker_, &NatureWorker::produced, this, &NaturePane::onProduced);
    thread_->start();

    debounce_ = new QTimer(this);
    debounce_->setSingleShot(true);
    debounce_->setInterval(150);
    connect(debounce_, &QTimer::timeout, this, &NaturePane::pushToWorker);
    connect(view_, &ImageView::sizeChanged, this, [this](int, int) { scheduleRender(); });

    rebuildList();
    if (list_->count() > 0) list_->setCurrentRow(0);
}

NaturePane::~NaturePane() {
    if (token_) token_->cancel();
    thread_->quit();
    thread_->wait(3000);
}

QWidget *NaturePane::buildPanel() {
    auto *inner = new QWidget;
    auto *v = new QVBoxLayout(inner);
    v->setContentsMargins(6, 6, 6, 6);
    v->setSpacing(6);

    // ------- 種類えらび
    {
        auto *box = new QGroupBox;
        trSet(box, "種類");
        auto *bv = new QVBoxLayout(box);
        bv->setSpacing(3);

        categoryBox_ = new ChoiceBox(box);
        {
            std::vector<const char *> cats;
            for (const std::string &c : fsx::NatureCatalog::categories()) cats.push_back(c.c_str());
            categoryBox_->setChoices(cats);
        }
        connect(categoryBox_, &QComboBox::currentIndexChanged, this, [this](int) { rebuildList(); });
        bv->addWidget(categoryBox_);

        searchEdit_ = new QLineEdit(box);
        trWatch(searchEdit_, [this] { searchEdit_->setPlaceholderText(TQ("名前で探す")); });
        connect(searchEdit_, &QLineEdit::textChanged, this, [this](const QString &) { rebuildList(); });
        bv->addWidget(searchEdit_);

        list_ = new QListWidget(box);
        list_->setMinimumHeight(170);
        connect(list_, &QListWidget::currentRowChanged, this, [this](int r) {
            if (r < 0 || loading_) return;
            QVariant d = list_->item(r)->data(Qt::UserRole);
            selectPreset(d.toString().toUtf8().constData());
        });
        bv->addWidget(list_, 1);
        v->addWidget(box);
    }

    // ------- 色
    {
        auto *box = new QGroupBox;
        trSet(box, "色");
        auto *bv = new QVBoxLayout(box);
        bv->setSpacing(3);
        paletteHost_ = new QWidget(box);
        new QVBoxLayout(paletteHost_);
        paletteHost_->layout()->setContentsMargins(0, 0, 0, 0);
        bv->addWidget(paletteHost_);

        auto *row = new QHBoxLayout;
        auto *add = new QPushButton(box);
        trSet(add, "色を足す");
        connect(add, &QPushButton::clicked, this, [this] {
            if (!preset_) return;
            palette_.push_back(fsx::nextPaletteColor(palette_, colorSeed_));
            rebuildPalette();
            scheduleRender();
        });
        auto *del = new QPushButton(box);
        trSet(del, "色を減らす");
        connect(del, &QPushButton::clicked, this, [this] {
            if (!preset_ || palette_.size() <= preset_->palette.size()) return;
            palette_.pop_back();
            rebuildPalette();
            scheduleRender();
        });
        auto *rst = new QPushButton(box);
        trSet(rst, "色を戻す");
        connect(rst, &QPushButton::clicked, this, [this] {
            if (!preset_) return;
            palette_ = preset_->paletteRGB();
            values_["hue"] = 0;
            values_["saturation"] = 1;
            values_["brightness"] = 1;
            rebuildPalette();
            rebuildParams();
            scheduleRender();
        });
        row->addWidget(add);
        row->addWidget(del);
        row->addWidget(rst);
        row->addStretch(1);
        bv->addLayout(row);
        v->addWidget(box);
    }

    // ------- パラメータ
    {
        auto *box = new QGroupBox;
        trSet(box, "パラメータ");
        auto *bv = new QVBoxLayout(box);
        bv->setSpacing(3);
        paramHost_ = new QWidget(box);
        auto *pv = new QVBoxLayout(paramHost_);
        pv->setContentsMargins(0, 0, 0, 0);
        pv->setSpacing(2);
        bv->addWidget(paramHost_);

        auto *row = new QHBoxLayout;
        auto *seed = new QPushButton(box);
        trSet(seed, "別の形");
        trTip(seed, "乱数シードを変えて、同じ種類の別の形を出します");
        connect(seed, &QPushButton::clicked, this, [this] {
            static std::mt19937 rng{std::random_device{}()};
            values_["seed"] = double(rng() % 100000);
            rebuildParams();
            scheduleRender();
        });
        auto *rnd = new QPushButton(box);
        trSet(rnd, "少しずらす");
        trTip(rnd, "各パラメータを初期値の近くでばらつかせます");
        connect(rnd, &QPushButton::clicked, this, [this] {
            if (!preset_) return;
            static std::mt19937 rng{std::random_device{}()};
            auto def = fsx::NatureCatalog::defaults(*preset_);
            for (const fsx::ParamSpec &s : fsx::NatureCatalog::specs(preset_->engine)) {
                double base = def.count(s.key) ? def[s.key] : s.def;
                double span = s.max - s.min;
                double r = double(rng() % 2001) / 1000.0 - 1.0;   // -1..1
                double x = base + r * 0.18 * span;
                x = std::min(std::max(x, s.min), s.max);
                if (s.isInteger) x = std::round(x);
                values_[s.key] = x;
            }
            values_["seed"] = double(rng() % 100000);
            rebuildParams();
            scheduleRender();
        });
        auto *rst = new QPushButton(box);
        trSet(rst, "初期値に戻す");
        connect(rst, &QPushButton::clicked, this, [this] {
            if (!preset_) return;
            double seedKeep = values_.count("seed") ? values_["seed"] : 1;
            values_ = fsx::NatureCatalog::defaults(*preset_);
            values_["seed"] = seedKeep;
            rebuildParams();
            scheduleRender();
        });
        row->addWidget(seed);
        row->addWidget(rnd);
        row->addWidget(rst);
        row->addStretch(1);
        bv->addLayout(row);
        v->addWidget(box);
    }

    // ------- 書き出し
    {
        auto *box = new QGroupBox;
        trSet(box, "書き出し");
        auto *bv = new QVBoxLayout(box);
        auto *row = new QHBoxLayout;
        outWidthSpin_ = new QSpinBox(box);
        outWidthSpin_->setRange(64, 20000);
        outWidthSpin_->setValue(1600);
        outWidthSpin_->setSingleStep(100);
        outWidthSpin_->setMaximumWidth(86);
        outHeightSpin_ = new QSpinBox(box);
        outHeightSpin_->setRange(64, 20000);
        outHeightSpin_->setValue(1200);
        outHeightSpin_->setSingleStep(100);
        outHeightSpin_->setMaximumWidth(86);
        connect(outWidthSpin_, &QSpinBox::valueChanged, this, [this](int) { scheduleRender(); });
        connect(outHeightSpin_, &QSpinBox::valueChanged, this, [this](int) { scheduleRender(); });
        row->addWidget(outWidthSpin_);
        row->addWidget(new QLabel("×", box));
        row->addWidget(outHeightSpin_);
        auto *save = new QPushButton(box);
        trSet(save, "PNG で保存");
        connect(save, &QPushButton::clicked, this, &NaturePane::saveHighRes);
        row->addWidget(save);
        bv->addLayout(row);
        v->addWidget(box);
    }

    v->addStretch(1);
    auto *scroll = new QScrollArea;
    scroll->setWidget(inner);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    scroll->setMinimumWidth(320);
    return scroll;
}

/// 細い画面ではパネルを下に回す
void NaturePane::setCompact(bool on) {
    if (!splitter_) return;
    Qt::Orientation want = on ? Qt::Vertical : Qt::Horizontal;
    if (splitter_->orientation() == want) return;
    splitter_->setOrientation(want);
    // 上下に積むときは、絵とパネルで高さを分け合う
    splitter_->setStretchFactor(0, on ? 3 : 1);
    splitter_->setStretchFactor(1, on ? 2 : 0);
    if (on) splitter_->setSizes({int(height() * 0.5), int(height() * 0.5)});
    else splitter_->setSizes({int(width() * 0.65), int(width() * 0.35)});
}

// ------------------------------------------------------------------ 一覧
void NaturePane::rebuildList() {
    const auto &cats = fsx::NatureCatalog::categories();
    int ci = categoryBox_ ? categoryBox_->currentIndex() : 0;
    if (ci < 0 || ci >= int(cats.size())) ci = 0;
    std::string cat = cats.empty() ? std::string() : cats[size_t(ci)];
    QString needle = searchEdit_ ? searchEdit_->text().trimmed() : QString();

    std::string keep = preset_ ? preset_->id : std::string();
    loading_ = true;
    list_->clear();
    int keepRow = -1;
    for (const fsx::NaturePreset &p : fsx::NatureCatalog::all()) {
        if (p.category != cat) continue;
        if (!needle.isEmpty()) {
            QString ja = QString::fromUtf8(p.name.c_str());
            QString en = TQ(p.name);
            if (!ja.contains(needle, Qt::CaseInsensitive) && !en.contains(needle, Qt::CaseInsensitive))
                continue;
        }
        auto *item = new QListWidgetItem(TQ(p.name));
        item->setData(Qt::UserRole, QString::fromUtf8(p.id.c_str()));
        list_->addItem(item);
        if (p.id == keep) keepRow = list_->count() - 1;
    }
    loading_ = false;
    if (keepRow >= 0) {
        loading_ = true;
        list_->setCurrentRow(keepRow);
        loading_ = false;
    }
}

void NaturePane::selectPreset(const std::string &id) {
    const fsx::NaturePreset *p = fsx::NatureCatalog::byID(id);
    if (!p) return;
    preset_ = p;
    values_ = fsx::NatureCatalog::defaults(*p);
    palette_ = p->paletteRGB();
    trWatch(nameLabel_, [this] {
        if (!preset_) return;
        nameLabel_->setText(TQ(preset_->category) + " / " + TQ(preset_->name));
    });
    rebuildParams();
    rebuildPalette();
    scheduleRender();
}

// ------------------------------------------------------------------ 中身
void NaturePane::rebuildParams() {
    auto *lay = qobject_cast<QVBoxLayout *>(paramHost_->layout());
    while (QLayoutItem *it = lay->takeAt(0)) {
        if (QWidget *w = it->widget()) w->deleteLater();
        delete it;
    }
    sliders_.clear();
    if (!preset_) return;

    auto addSpecs = [&](const std::vector<fsx::ParamSpec> &specs) {
        for (const fsx::ParamSpec &s : specs) {
            double val = values_.count(s.key) ? values_[s.key] : s.def;
            int dec = s.isInteger ? 0 : ((s.max - s.min) <= 2.5 ? 3 : 2);
            auto *sl = new ParamSlider(s.label.c_str(), s.min, s.max, val, dec, paramHost_);
            std::string key = s.key;
            bool isInt = s.isInteger;
            connect(sl, &ParamSlider::valueChanged, this, [this, key, isInt](double d) {
                values_[key] = isInt ? std::round(d) : d;
                scheduleRender();
            });
            lay->addWidget(sl);
            sliders_.push_back(sl);
        }
    };
    addSpecs(fsx::NatureCatalog::specs(preset_->engine));
    auto *sep = new QLabel(paramHost_);
    trSet(sep, "共通");
    sep->setStyleSheet("color:#888; margin-top:4px;");
    lay->addWidget(sep);
    addSpecs(fsx::NatureCatalog::commonSpecs());
}

void NaturePane::rebuildPalette() {
    auto *lay = qobject_cast<QVBoxLayout *>(paletteHost_->layout());
    while (QLayoutItem *it = lay->takeAt(0)) {
        if (QWidget *w = it->widget()) w->deleteLater();
        if (QLayout *l = it->layout()) {
            while (QLayoutItem *k = l->takeAt(0)) {
                if (QWidget *w2 = k->widget()) w2->deleteLater();
                delete k;
            }
            delete l;
        }
        delete it;
    }
    if (!preset_) return;

    const std::vector<std::string> &labels = fsx::NatureCatalog::paletteLabels(preset_->engine);
    QHBoxLayout *row = nullptr;
    for (size_t i = 0; i < palette_.size(); i++) {
        if (i % 2 == 0) {
            row = new QHBoxLayout;
            row->setSpacing(4);
            lay->addLayout(row);
        }
        auto *sw = new ColorSwatch(paletteHost_);
        sw->setRGB(palette_[i]);
        size_t idx = i;
        connect(sw, &ColorSwatch::colorChanged, this, [this, idx](const fsx::RGB &c) {
            if (idx < palette_.size()) palette_[idx] = c;
            scheduleRender();
        });
        row->addWidget(sw);
        auto *lb = new QLabel(paletteHost_);
        if (i < labels.size()) {
            std::string t = labels[i];
            trWatch(lb, [lb, t] { lb->setText(TQ(t)); });
        } else {
            trWatch(lb, [lb] { lb->setText(TQ("追加の色")); });
        }
        QFont f = lb->font();
        f.setPointSizeF(f.pointSizeF() - 1.0);
        lb->setFont(f);
        // 細い画面では縮んでよい（全文はツールチップで見られる）
        lb->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        row->addWidget(lb, 1);
    }
}

// ------------------------------------------------------------------ 描画
void NaturePane::scheduleRender() {
    if (loading_) return;
    debounce_->start();
}

void NaturePane::pushToWorker() {
    if (!preset_) return;
    int vw = std::max(64, view_->width()), vh = std::max(64, view_->height());
    // 書き出しの縦横比に合わせ、画面に収まる大きさで作る
    double ar = double(outWidthSpin_->value()) / std::max(1, outHeightSpin_->value());
    int w = vw, h = int(vw / ar);
    if (h > vh) {
        h = vh;
        w = int(vh * ar);
    }
    // 下見は長辺 900 までにする（macOS 版と同じ。自然物は計算が重い）
    const int kPreviewMax = 900;
    int longSide = std::max(w, h);
    if (longSide > kPreviewMax) {
        double k = double(kPreviewMax) / longSide;
        w = int(w * k);
        h = int(h * k);
    }
    w = std::max(64, w);
    h = std::max(64, h);

    if (token_) token_->cancel();
    token_ = std::make_shared<fsx::CancelToken>();

    NatureWorker::Request r;
    r.preset = *preset_;
    r.values = values_;
    r.palette = palette_;
    r.width = w;
    r.height = h;
    r.serial = ++serial_;
    r.token = token_;

    statusLabel_->setText(TQ("計算中…"));
    NatureWorker *worker = worker_;
    QMetaObject::invokeMethod(worker, [worker, r] { worker->run(r); }, Qt::QueuedConnection);
}

void NaturePane::onProduced(quint64 serial, QImage image, QString status) {
    if (serial < shown_) return;
    shown_ = serial;
    view_->setImage(image);
    statusLabel_->setText(status);
    emit statusChanged(status);
}

// ------------------------------------------------------------------ 保存
void NaturePane::saveHighRes() {
    if (!preset_) return;
    int w = outWidthSpin_->value(), h = outHeightSpin_->value();
    QString suggest = QString::fromUtf8(preset_->name.c_str()) + ".png";
    QString path = QFileDialog::getSaveFileName(this, TQ("PNG で保存"), suggest, "PNG (*.png)");
    if (path.isEmpty()) return;

    std::string s = fsx::TF("高解像度で生成中… %d×%d", w, h);
    statusLabel_->setText(QString::fromUtf8(s.c_str()));
    QApplication::setOverrideCursor(Qt::WaitCursor);
    QApplication::processEvents();
    std::vector<uint32_t> px = fsx::renderNature(*preset_, values_, palette_, w, h, nullptr);
    QApplication::restoreOverrideCursor();

    if (px.empty()) {
        statusLabel_->setText(TQ("保存に失敗しました"));
        return;
    }
    QImage img(reinterpret_cast<const uchar *>(px.data()), w, h, w * 4, QImage::Format_RGBX8888);
    if (!img.save(path, "PNG")) {
        statusLabel_->setText(TQ("保存に失敗しました"));
        return;
    }
    std::string ok = fsx::TF("保存しました: %s", QFileInfo(path).fileName().toUtf8().constData());
    statusLabel_->setText(QString::fromUtf8(ok.c_str()));
}

// ------------------------------------------------------------------ ライブラリ
fsx::Snapshot NaturePane::snapshot() const {
    fsx::Snapshot s;
    if (preset_) {
        s.natureID = preset_->id;
        s.natureValues = values_;
        s.naturePalette = palette_;
    }
    return s;
}

void NaturePane::applySnapshot(const fsx::Snapshot &s) {
    if (!s.isNature()) return;
    const fsx::NaturePreset *p = fsx::NatureCatalog::byID(s.natureID);
    if (!p) return;
    preset_ = p;
    values_ = s.natureValues.empty() ? fsx::NatureCatalog::defaults(*p) : s.natureValues;
    palette_ = s.naturePalette.empty() ? p->paletteRGB() : s.naturePalette;

    // 一覧の選択も合わせる
    const auto &cats = fsx::NatureCatalog::categories();
    for (size_t i = 0; i < cats.size(); i++) {
        if (cats[i] == p->category) {
            categoryBox_->setIndexQuiet(int(i));
            break;
        }
    }
    searchEdit_->clear();
    rebuildList();
    rebuildParams();
    rebuildPalette();
    scheduleRender();
}
