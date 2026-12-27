// お気に入りライブラリの画面（macOS 版 Library/LibraryView.swift に対応）
#pragma once
#include <QElapsedTimer>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QWidget>

#include "Controls.h"
#include "fsx_library.h"

class LibraryPane : public QWidget {
    Q_OBJECT
public:
    explicit LibraryPane(QWidget *parent = nullptr);

    fsx::Library &store() { return store_; }
    /// 1 件足す。thumb は縮小して保存する
    void addItem(const QString &name, const fsx::Snapshot &s, const QImage &thumb);
    void refresh();

signals:
    /// 選んだ 1 件を呼び戻す
    void requestLoad(const fsx::Snapshot &s);
    void statusChanged(const QString &text);

private:
    const fsx::LibraryItem *selected() const;
    void loadSelected();

    fsx::Library store_;
    QListWidget *list_ = nullptr;
    QLineEdit *searchEdit_ = nullptr;
    ChoiceBox *kindBox_ = nullptr;
    QLabel *infoLabel_ = nullptr;
    QString tapID_;   // 最後に指で押したもの
    QElapsedTimer tapTime_;
};
