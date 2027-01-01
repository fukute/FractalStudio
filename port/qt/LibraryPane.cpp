#include "LibraryPane.h"

#include <QFileDialog>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QMessageBox>
#include <QStandardPaths>
#include <QPushButton>
#include <QVBoxLayout>

#include "TouchUI.h"
#include "Tr.h"
#include "fsx_l10n.h"

// 絞り込みの値は保存データと突き合わせるので日本語の識別子のまま持つ
static const char *kKinds[] = {"すべて", "平面", "高低差", "3D", "ブッダブロ", "自然物"};

LibraryPane::LibraryPane(QWidget *parent)
    : QWidget(parent), store_(fsx::Library::defaultFolder()) {
    store_.load();

    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(6, 6, 6, 6);
    v->setSpacing(6);

    {
        auto *row = new QHBoxLayout;
        searchEdit_ = new QLineEdit(this);
        trWatch(searchEdit_, [this] { searchEdit_->setPlaceholderText(TQ("名前で探す")); });
        connect(searchEdit_, &QLineEdit::textChanged, this, [this](const QString &) { refresh(); });
        row->addWidget(searchEdit_, 1);

        kindBox_ = new ChoiceBox(this);
        kindBox_->setChoices({kKinds[0], kKinds[1], kKinds[2], kKinds[3], kKinds[4], kKinds[5]});
        connect(kindBox_, &QComboBox::currentIndexChanged, this, [this](int) { refresh(); });
        row->addWidget(kindBox_);
        v->addLayout(row);
    }

    list_ = new QListWidget(this);
    list_->setViewMode(QListView::IconMode);
    // 電話の画面では 2 列に並ぶ大きさにする
    list_->setIconSize(isTouchUI() ? QSize(156, 104) : QSize(180, 120));
    list_->setGridSize(isTouchUI() ? QSize(174, 150) : QSize(196, 164));
    list_->setResizeMode(QListView::Adjust);
    list_->setMovement(QListView::Static);
    list_->setWordWrap(true);
    list_->setSpacing(4);
    if (isTouchUI()) {
        // 指で使う画面ではダブルクリックの知らせが来ないので、続けて 2 回押したかを自分で見る
        connect(list_, &QListWidget::itemClicked, this, [this](QListWidgetItem *it) {
            const QString id = it->data(Qt::UserRole).toString();
            const bool twice = tapTime_.isValid() && tapTime_.elapsed() < 450 && id == tapID_;
            tapID_ = twice ? QString() : id;
            tapTime_.start();
            if (twice) loadSelected();
        });
    } else {
        connect(list_, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *) { loadSelected(); });
    }
    connect(list_, &QListWidget::currentRowChanged, this, [this](int) {
        const fsx::LibraryItem *it = selected();
        if (!it) {
            infoLabel_->clear();
            return;
        }
        std::string s = fsx::TF("%s ／ 倍率 %.4g 倍 ／ %s",
                                fsx::T(it->snapshot.kindName().c_str()),
                                it->snapshot.magnitude(), it->created.c_str());
        infoLabel_->setText(QString::fromUtf8(s.c_str()));
    });
    enableFingerScroll(list_);
    v->addWidget(list_, 1);

    infoLabel_ = new QLabel(this);
    {
        QFont f = infoLabel_->font();
        f.setPointSizeF(f.pointSizeF() - 0.5);
        infoLabel_->setFont(f);
    }
    infoLabel_->setStyleSheet("color:#888;");
    v->addWidget(infoLabel_);

    {
        auto *row = new QHBoxLayout;
        auto *load = new QPushButton(this);
        trSet(load, "呼び戻す");
        connect(load, &QPushButton::clicked, this, [this] { loadSelected(); });

        auto *ren = new QPushButton(this);
        trSet(ren, "名前を変える");
        connect(ren, &QPushButton::clicked, this, [this] {
            const fsx::LibraryItem *it = selected();
            if (!it) return;
            bool ok = false;
            QString name = QInputDialog::getText(this, TQ("名前を変える"), TQ("名前"),
                                                 QLineEdit::Normal,
                                                 QString::fromUtf8(it->name.c_str()), &ok);
            if (!ok || name.isEmpty()) return;
            store_.rename(it->id, name.toUtf8().constData());
            refresh();
        });

        auto *dup = new QPushButton(this);
        trSet(dup, "複製");
        connect(dup, &QPushButton::clicked, this, [this] {
            const fsx::LibraryItem *it = selected();
            if (!it) return;
            store_.duplicate(it->id);
            refresh();
        });

        auto *del = new QPushButton(this);
        trSet(del, "削除");
        connect(del, &QPushButton::clicked, this, [this] {
            const fsx::LibraryItem *it = selected();
            if (!it) return;
            QString name = QString::fromUtf8(it->name.c_str());
            if (QMessageBox::question(this, TQ("削除"),
                                      TQ("削除しますか") + "\n" + name) != QMessageBox::Yes)
                return;
            store_.remove(it->id);
            refresh();
        });

        auto *exp = new QPushButton(this);
        trSet(exp, "書き出す");
        connect(exp, &QPushButton::clicked, this, [this] {
            const QString path = withSuffix(QFileDialog::getSaveFileName(this, TQ("書き出す"), "FractalStudioLibrary.json",
                                                                         "JSON (*.json)"), "json");
            if (path.isEmpty()) return;
            // Android で選んだ場所（content://…）には C++ の標準の方法では書けないので、
            // いったん手元に書いてから、Qt に写してもらう
            const QString tmp = QStandardPaths::writableLocation(QStandardPaths::TempLocation) + "/fsx_export.json";
            const bool viaTemp = path.startsWith("content:");
            const QString dst = viaTemp ? tmp : path;
            bool ok = store_.exportAll(dst.toUtf8().constData());
            if (ok && viaTemp) ok = copyFileBytes(tmp, path);
            emit statusChanged(ok ? TQ("保存しました") : TQ("保存に失敗しました"));
            if (viaTemp) QFile::remove(tmp);
            if (ok) return;
            discardEmpty(path);
            QMessageBox::warning(this, TQ("書き出す"), TQ("保存に失敗しました"));
        });

        auto *imp = new QPushButton(this);
        trSet(imp, "取り込む");
        connect(imp, &QPushButton::clicked, this, [this] {
            QString path = QFileDialog::getOpenFileName(this, TQ("取り込む"), QString(), "JSON (*.json)");
            if (path.isEmpty()) return;
            QString src = path;
            if (path.startsWith("content:")) {
                src = QStandardPaths::writableLocation(QStandardPaths::TempLocation) + "/fsx_import.json";
                copyFileBytes(path, src);
            }
            int n = store_.importFile(src.toUtf8().constData());
            if (n < 0) {
                QMessageBox::warning(this, TQ("取り込む"),
                                     QString::fromUtf8(store_.lastError().c_str()));
                return;
            }
            refresh();
            emit statusChanged(QString::fromUtf8(fsx::TF("%d / %d 件", n, int(store_.items().size())).c_str()));
        });

        // 細い画面でも収まるように 2 段に分ける
        row->addWidget(load);
        row->addWidget(ren);
        row->addWidget(dup);
        row->addWidget(del);
        row->addStretch(1);
        v->addLayout(row);

        auto *row2 = new QHBoxLayout;
        row2->addStretch(1);
        row2->addWidget(exp);
        row2->addWidget(imp);
        v->addLayout(row2);
    }

    refresh();
    trWatch(this, [this] { refresh(); });
}

const fsx::LibraryItem *LibraryPane::selected() const {
    int r = list_->currentRow();
    if (r < 0) return nullptr;
    QString id = list_->item(r)->data(Qt::UserRole).toString();
    return store_.find(id.toUtf8().constData());
}

void LibraryPane::loadSelected() {
    const fsx::LibraryItem *it = selected();
    if (!it) return;
    emit requestLoad(it->snapshot);
}

void LibraryPane::refresh() {
    QString keep;
    if (list_->currentRow() >= 0) keep = list_->item(list_->currentRow())->data(Qt::UserRole).toString();

    list_->clear();
    QString needle = searchEdit_ ? searchEdit_->text().trimmed() : QString();
    int ki = kindBox_ ? kindBox_->currentIndex() : 0;
    std::string kind = (ki > 0 && ki < 6) ? kKinds[ki] : std::string();

    int keepRow = -1;
    for (const fsx::LibraryItem &it : store_.items()) {
        if (!kind.empty() && it.snapshot.kindName() != kind) continue;
        QString name = QString::fromUtf8(it.name.c_str());
        if (!needle.isEmpty() && !name.contains(needle, Qt::CaseInsensitive)) continue;

        auto *item = new QListWidgetItem(name);
        item->setData(Qt::UserRole, QString::fromUtf8(it.id.c_str()));
        QImage thumb(QString::fromUtf8(store_.thumbnailPath(it.id).c_str()));
        if (!thumb.isNull()) item->setIcon(QIcon(QPixmap::fromImage(thumb)));
        item->setTextAlignment(Qt::AlignHCenter | Qt::AlignTop);
        list_->addItem(item);
        if (!keep.isEmpty() && QString::fromUtf8(it.id.c_str()) == keep) keepRow = list_->count() - 1;
    }
    if (keepRow >= 0) list_->setCurrentRow(keepRow);
}

void LibraryPane::addItem(const QString &name, const fsx::Snapshot &s, const QImage &thumb) {
    std::string id = store_.add(name.toUtf8().constData(), s);
    if (!thumb.isNull()) {
        QImage small = thumb.width() > 480
                           ? thumb.scaledToWidth(480, Qt::SmoothTransformation)
                           : thumb;
        small.save(QString::fromUtf8(store_.thumbnailPath(id).c_str()), "PNG");
    }
    refresh();
    emit statusChanged(TQ("保存しました"));
}
