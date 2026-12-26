#include "MainWindow.h"

#include <QClipboard>
#include <QActionGroup>
#include <QApplication>
#include <QInputDialog>
#include <QLabel>
#include <QMenuBar>
#include <QMessageBox>
#include <QSettings>
#include <QStatusBar>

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
            [this](const QString &s) { statusLabel_->setText(s); });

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

    trWatch(this, [this] { setWindowTitle(TQ("フラクタル スタジオ")); });
    resize(1360, 900);
}

/// 窓の幅で、横に並べるか上下に積むかを決める。
/// タブは一度に 1 つしか見えないので、見えていないタブも一緒に切り替える
/// （そうしないと、隠れているタブの最小幅が窓を縮められなくする）
void MainWindow::resizeEvent(QResizeEvent *e) {
    QMainWindow::resizeEvent(e);
    bool compact = width() < 820;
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
    trSet(lib, "ライブラリに保存");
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
                               "https://github.com/fukute/FractalStudio");
    });
}

void MainWindow::setLanguage(fsx::Lang l) {
    if (fsx::language() == l) return;
    fsx::setLanguage(l);
    QSettings().setValue("language", QString::fromUtf8(fsx::languageCode()));
    Retranslator::shared().runAll();
}

void MainWindow::saveToLibrary() {
    bool nature = (tabs_->currentIndex() == 1);
    fsx::Snapshot s = nature ? nature_->snapshot() : fractal_->snapshot();
    QImage thumb = nature ? nature_->currentImage() : fractal_->currentImage();

    bool ok = false;
    QString suggest = nature ? TQ("自然物") : TQ("平面");
    QString name = QInputDialog::getText(this, TQ("ライブラリに保存"), TQ("名前"),
                                         QLineEdit::Normal, suggest, &ok);
    if (!ok || name.isEmpty()) return;
    library_->addItem(name, s, thumb);
}
