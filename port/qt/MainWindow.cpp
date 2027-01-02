#include "MainWindow.h"

#include <QClipboard>
#include <QActionGroup>
#include <QApplication>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QMenuBar>
#include <QMessageBox>
#include <QPainter>
#include <QSettings>
#include <QStatusBar>
#include <QTimer>
#include <QToolButton>

#include "DrawerLayout.h"
#include "TouchUI.h"
#include "Tr.h"

MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent) {
    tabs_ = new QTabWidget(this);
    fractal_ = new FractalPane(tabs_);
    nature_ = new NaturePane(tabs_);
    library_ = new LibraryPane(tabs_);
    tabs_->addTab(fractal_, QString());
    tabs_->addTab(nature_, QString());
    tabs_->addTab(library_, QString());
    trWatch(tabs_, [this] {
        tabs_->setTabText(0, TQ("数式"));
        tabs_->setTabText(1, TQ("自然物"));
        tabs_->setTabText(2, TQ("ライブラリ"));
    });
    setCentralWidget(tabs_);

    // 下の帯。showMessage は文字の長さで窓の最小幅が決まってしまうので、
    // 縮んでよいラベルを自分で置く（細い画面でも窓を小さくできるようにするため）
    statusLabel_ = new QLabel(this);
    statusLabel_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    statusBar()->addWidget(statusLabel_, 1);
    statusBar()->setSizeGripEnabled(false);

    connect(fractal_, &FractalPane::statusChanged, this,
            [this](const QString &s) { if (tabs_->currentIndex() == 0) statusLabel_->setText(s); });
    connect(nature_, &NaturePane::statusChanged, this,
            [this](const QString &s) { if (tabs_->currentIndex() == 1) statusLabel_->setText(s); });
    connect(library_, &LibraryPane::statusChanged, this,
            [this](const QString &s) {
                statusLabel_->setText(s);
                if (isTouchUI()) toast(s);
            });
    connect(tabs_, &QTabWidget::currentChanged, this, [this](int i) { if (i < 2) natureInFront_ = (i == 1); });
    connect(fractal_, &FractalPane::favoriteRequested, this, &MainWindow::saveToLibrary);
    connect(nature_, &NaturePane::favoriteRequested, this, &MainWindow::saveToLibrary);
    connect(library_, &LibraryPane::requestAdd, this, &MainWindow::saveToLibrary);
    connect(library_, &LibraryPane::requestOverwrite, this, [this](const QString &id) {
        library_->overwriteItem(id, natureInFront_ ? nature_->snapshot() : fractal_->snapshot(),
                                natureInFront_ ? nature_->currentImage() : fractal_->currentImage());
    });
    if (isTouchUI()) {
        connect(fractal_, &FractalPane::notice, this, &MainWindow::toast);
        connect(nature_, &NaturePane::notice, this, &MainWindow::toast);
    }

    connect(library_, &LibraryPane::requestLoad, this, [this](const fsx::Snapshot &s) {
        if (s.isNature()) {
            nature_->applySnapshot(s);
            tabs_->setCurrentIndex(1);
        } else {
            fractal_->applySnapshot(s);
            tabs_->setCurrentIndex(0);
        }
    });

    buildMenus();
    if (isTouchUI()) buildTouchMenu();

    trWatch(this, [this] { setWindowTitle(TQ("フラクタル スタジオ")); });
    resize(1360, 900);
}

MainWindow::~MainWindow() {
    // 先に両方を打ち切っておく（片方の終わりを待つ間、もう片方が走り続けないように）
    fractal_->stop();
    nature_->stop();
}

/// 窓の幅で、横に並べるか上下に積むかを決める。
/// タブは一度に 1 つしか見えないので、見えていないタブも一緒に切り替える
/// （そうしないと、隠れているタブの最小幅が窓を縮められなくする）
void MainWindow::resizeEvent(QResizeEvent *e) {
    QMainWindow::resizeEvent(e);
    // 電話は横向きにすると幅が 820 を超えるが、高さが無いので引き出しのままにする
    bool compact = width() < 820 || (isTouchUI() && qMin(width(), height()) < 600);
    fractal_->setCompact(compact);
    nature_->setCompact(compact);
}

void MainWindow::buildMenus() {
    // ---------------- ファイル
    QMenu *file = menuBar()->addMenu(QString());
    trWatch(file, [file] { file->setTitle(TQ("ファイル")); });

    QAction *save = file->addAction(QString());
    trSet(save, "PNG で保存");
    save->setShortcut(QKeySequence::Save);
    connect(save, &QAction::triggered, this, [this] {
        if (tabs_->currentIndex() == 1) nature_->saveHighRes();
        else fractal_->saveHighRes();
    });

    QAction *lib = file->addAction(QString());
    trSet(lib, "お気に入りに追加");
    lib->setShortcut(QKeySequence("Ctrl+D"));
    connect(lib, &QAction::triggered, this, &MainWindow::saveToLibrary);

    file->addSeparator();
    QAction *quit = file->addAction(QString());
    trSet(quit, "終了");
    quit->setShortcut(QKeySequence::Quit);
    connect(quit, &QAction::triggered, qApp, &QApplication::quit);

    // ---------------- 表示
    QMenu *view = menuBar()->addMenu(QString());
    trWatch(view, [view] { view->setTitle(TQ("表示")); });

    QAction *reset = view->addAction(QString());
    trSet(reset, "表示を戻す");
    reset->setShortcut(QKeySequence("Ctrl+0"));
    connect(reset, &QAction::triggered, this, [this] { fractal_->resetView(); });

    QAction *undo = view->addAction(QString());
    trSet(undo, "一つ前に戻る");
    undo->setShortcut(QKeySequence::Undo);
    connect(undo, &QAction::triggered, this, [this] { if (tabs_->currentIndex() == 0) fractal_->undoView(); });

    QAction *copy = view->addAction(QString());
    trSet(copy, "中心座標をコピー");
    connect(copy, &QAction::triggered, this,
            [this] { QApplication::clipboard()->setText(fractal_->regionText()); });

    QMenu *lang = view->addMenu(QString());
    trWatch(lang, [lang] { lang->setTitle(TQ("言語")); });
    auto *group = new QActionGroup(this);
    langJA_ = lang->addAction(QString::fromUtf8(fsx::languageNativeName(fsx::Lang::JA)));
    langEN_ = lang->addAction(QString::fromUtf8(fsx::languageNativeName(fsx::Lang::EN)));
    for (QAction *a : {langJA_, langEN_}) {
        a->setCheckable(true);
        group->addAction(a);
    }
    touchActions_ = {save, lib, nullptr, undo, reset, copy, nullptr, langJA_, langEN_, nullptr};
    (fsx::language() == fsx::Lang::EN ? langEN_ : langJA_)->setChecked(true);
    connect(langJA_, &QAction::triggered, this, [this] { setLanguage(fsx::Lang::JA); });
    connect(langEN_, &QAction::triggered, this, [this] { setLanguage(fsx::Lang::EN); });

    // ---------------- ヘルプ
    QMenu *help = menuBar()->addMenu(QString());
    trWatch(help, [help] { help->setTitle(TQ("ヘルプ")); });
    QAction *about = help->addAction(QString());
    trSet(about, "このアプリについて");
    connect(about, &QAction::triggered, this, [this] {
        QMessageBox::about(this, TQ("このアプリについて"),
                           TQ("フラクタル スタジオ") + "\n\n" +
                               TQ("計算部分は macOS 版と同じ C のコードを使っています。") + "\n" +
                               TQ("画面には Qt（LGPLv3）を使っています。") + "\n" +
                               "https://github.com/fukute/FractalStudio");
    });
    touchActions_.push_back(about);
}

/// 縦に並んだ 3 つの点（文字の ⋮ は書体によって位置がずれるので、自分で描く）
static QIcon dotsIcon(const QColor &c) {
    QPixmap px(96, 96);
    px.fill(Qt::transparent);
    QPainter p(&px);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(c);
    for (int y : {22, 48, 74}) p.drawEllipse(QPointF(48, y), 8, 8);
    return QIcon(px);
}

void MainWindow::buildTouchMenu() {
    // Android では帯が OS 側のメニューに回され、開く手段が無くなる。
    // 帯は消して、同じ項目をタブの並びの右端から出す
    menuBar()->setNativeMenuBar(false);
    menuBar()->hide();
    statusBar()->hide();   // 状態は絵の上の情報（▼）に出る

    auto *menu = new QMenu(this);
    menu->setMinimumWidth(230);
    for (QAction *a : touchActions_) {
        if (!a) { menu->addSeparator(); continue; }
        a->setShortcut(QKeySequence());
        menu->addAction(a);
    }
    // QTabWidget は sizeHint で置き場所を決めるので、余白の無い入れ物に入れて大きさをそろえる
    auto *corner = new QWidget(tabs_);
    auto *cl = new QHBoxLayout(corner);
    cl->setContentsMargins(0, 0, 0, 0);
    auto *b = new QToolButton(corner);
    b->setObjectName("touchMenu");
    cl->addWidget(b);
    b->setIcon(dotsIcon(palette().color(QPalette::WindowText)));
    b->setIconSize(QSize(24, 24));
    b->setFixedSize(48, 40);
    b->setAutoRaise(true);
    b->setStyleSheet("QToolButton { border: none; } QToolButton::menu-indicator { image: none; }");
    b->setPopupMode(QToolButton::InstantPopup);
    b->setMenu(menu);
    tabs_->setCornerWidget(corner, Qt::TopRightCorner);
    tabs_->setDocumentMode(true);
}

void MainWindow::toast(const QString &text) {
    if (!toast_) {
        toast_ = new QLabel(this);
        toast_->setAttribute(Qt::WA_TransparentForMouseEvents, true);
        toast_->setAlignment(Qt::AlignCenter);
        toast_->setWordWrap(true);
        toast_->setStyleSheet("QLabel { background: rgba(0,0,0,200); color: white; border-radius: 14px; padding: 8px 14px; }");
        toastTimer_ = new QTimer(this);
        toastTimer_->setSingleShot(true);
        connect(toastTimer_, &QTimer::timeout, toast_, &QLabel::hide);
    }
    toast_->setText(text);
    int w = qMin(width() - 40, qMax(160, toast_->fontMetrics().horizontalAdvance(text) + 40));
    toast_->resize(w, toast_->heightForWidth(w));
    toast_->move((width() - w) / 2, height() - toast_->height() - 28);
    toast_->show();
    toast_->raise();
    toastTimer_->start(2500);
}

/// Android の「戻る」。開いているものを閉じ、最初の画面で続けて 2 回押したら終わる
void MainWindow::keyPressEvent(QKeyEvent *e) {
    if (e->key() != Qt::Key_Back) {
        QMainWindow::keyPressEvent(e);
        return;
    }
    const int i = tabs_->currentIndex();
    DrawerLayout *d = i == 0 ? fractal_->drawer() : i == 1 ? nature_->drawer() : nullptr;
    if (d && d->isCompact() && d->isOpen()) {
        d->setOpen(false);
        e->accept();
    } else if (i != 0) {
        tabs_->setCurrentIndex(0);
        e->accept();
    } else if (!backTime_.isValid() || backTime_.elapsed() > 2500) {
        backTime_.start();
        toast(TQ("もう一度押すと終了します"));
        e->accept();
    } else {
        e->ignore();   // Qt に任せる（窓が閉じて終わる）
    }
}

void MainWindow::setLanguage(fsx::Lang l) {
    if (fsx::language() == l) return;
    fsx::setLanguage(l);
    QSettings().setValue("language", QString::fromUtf8(fsx::languageCode()));
    Retranslator::shared().runAll();
}

void MainWindow::saveToLibrary() {
    const bool nature = natureInFront_;
    fsx::Snapshot s = nature ? nature_->snapshot() : fractal_->snapshot();
    QImage thumb = nature ? nature_->currentImage() : fractal_->currentImage();

    bool ok = false;
    // 名前は macOS 版と同じ付け方（自然物は種類の名前、ほかは「平面 ×倍率」）
    QString suggest;
    if (nature) {
        const fsx::NaturePreset *p = fsx::NatureCatalog::byID(s.natureID);
        suggest = p ? TQ(p->name) : TQ("自然物");
    } else {
        suggest = TQ(s.kindName()) + QString::fromUtf8(" ×") + QString::number(s.magnitude(), 'g', 3);
    }
    QString name = QInputDialog::getText(this, TQ("お気に入りに追加"), TQ("名前"),
                                         QLineEdit::Normal, suggest, &ok);
    if (!ok || name.isEmpty()) return;
    library_->addItem(name, s, thumb);
    if (!isTouchUI() && tabs_->currentIndex() != 2) toast(TQ("お気に入りに追加しました"));
}
