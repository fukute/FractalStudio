// お気に入りライブラリの画面（macOS 版 Library/LibraryView.swift に対応）
#pragma once
#include <QElapsedTimer>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QWidget>

#include "Controls.h"
#include "fsx_library.h"

class LibraryShare;

class LibraryPane : public QWidget {
    Q_OBJECT
public:
    explicit LibraryPane(QWidget *parent = nullptr);
    ~LibraryPane() override;

    fsx::Library &store() { return store_; }
    LibraryShare *share() { return share_; }
    /// 1 件足す。thumb は縮小して保存する
    void addItem(const QString &name, const fsx::Snapshot &s, const QImage &thumb);
    /// 1 件を、いまの状態で上書きする
    void overwriteItem(const QString &id, const fsx::Snapshot &s, const QImage &thumb);
    void refresh();

signals:
    /// 選んだ 1 件を呼び戻す
    void requestLoad(const fsx::Snapshot &s);
    /// いま画面に出ている絵を足したい（名前を聞いて addItem を呼ぶのは窓の側）
    void requestAdd();
    /// いま画面に出ている絵で、この 1 件を上書きしたい
    void requestOverwrite(const QString &id);
    void statusChanged(const QString &text);

protected:
    void showEvent(QShowEvent *e) override;

private:
    const fsx::LibraryItem *selected() const;
    void loadSelected();
    void renameSelected();
    void duplicateSelected();
    void removeSelected();
    void saveThumb(const std::string &id, const QImage &thumb);
    void showInfo();
    void showShare();

    fsx::Library store_;
    QListWidget *list_ = nullptr;
    QLineEdit *searchEdit_ = nullptr;
    ChoiceBox *kindBox_ = nullptr;
    QLabel *infoLabel_ = nullptr;
    QLabel *emptyLabel_ = nullptr;
    QPushButton *shareButton_ = nullptr;
    LibraryShare *share_ = nullptr;
    QString tapID_;   // 最後に指で押したもの
    QElapsedTimer tapTime_;
};
