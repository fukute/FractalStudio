// お気に入りの共有（macOS・iOS 版 Library/LibraryShare.swift に対応）
//
// Google ドライブや OneDrive などのフォルダに置いた 1 つのファイルに、どの端末のアプリも
// 合わせる。通信は各クラウドのアプリに任せるので、サーバーもログインも要らない。
// 合わせ方とファイルの形は shared/fsx_library.h（Library::merge）にある。
#pragma once
#include <QDateTime>
#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <QThreadPool>
#include <QTimer>

#include "fsx_library.h"

class LibraryShare : public QObject {
    Q_OBJECT
public:
    LibraryShare(fsx::Library *store, QObject *parent = nullptr);
    ~LibraryShare() override;

    bool isOn() const { return !path_.isEmpty(); }
    bool isBusy() const { return busy_; }
    /// 画面に出す場所の名前
    QString place() const;
    /// 最後に合わせた時刻（まだなら無効）と、いま起きている問題（無ければ空）
    QDateTime lastSync() const { return last_; }
    QString problem() const { return problem_; }

    /// 共有を始める。create はこれから作るファイル、そうでなければ既にある共有ファイル。
    /// 1 回目がうまくいったときだけ有効になり、結果は began で知らせる
    void begin(const QString &path, bool create);
    void end();
    /// 手元が変わったので、少し待ってから合わせる
    void poke();
    /// いますぐ合わせる
    void syncNow();

    /// ファイルを選ぶ画面を最初に開く場所（見つかったクラウドのフォルダ）
    static QString cloudFolder();

signals:
    void stateChanged();
    /// ほかの端末の変更を手元に入れた
    void merged(int received, int removed);
    void began(bool ok, const QString &why);

private:
    struct Job;
    struct Result;
    static Result run(const Job &job);
    void launch(bool onlyIfFileChanged);
    void done(const QString &path, const Result &r);
    void finish(const Result &r);

    fsx::Library *store_ = nullptr;
    QThreadPool *pool_ = nullptr;
    QTimer *soon_ = nullptr;   // 手元が変わったあと
    QTimer *watch_ = nullptr;  // ほかの端末が書き換えたかを見る
    QString path_, trying_;
    bool create_ = false, busy_ = false, again_ = false;
    QString stamp_;            // 最後に合わせたときの、共有ファイルの大きさと時刻
    QDateTime last_;
    QString problem_;
    uint broken_ = 0;          // 壊れて読めなかった中身の目印
    QElapsedTimer brokenFor_;
};

/// 共有の設定画面
void showShareDialog(QWidget *parent, LibraryShare *share);
