// 時間のかかる処理を、画面を止めずに待つ（途中でやめられる）
#pragma once
#include <QImage>
#include <QMutex>
#include <QString>
#include <functional>

#include "fsx_render.h"

class QWidget;

/// 別スレッドの仕事から、待っている窓へ途中経過を伝える。どのメソッドも別スレッドから呼んでよい
class Job {
public:
    fsx::CancelToken token;
    bool stopped() const { return token.cancelled(); }

    void setText(const QString &s);
    void setProgress(double p);              // 0〜1
    void setPreview(const QImage &img);      // 途中のコマ

private:
    friend bool runJob(QWidget *, const QString &, const std::function<void(Job &)> &);
    QMutex m_;
    QString text_;
    double progress_ = -1;
    QImage preview_;
    bool textNew_ = false, previewNew_ = false;
};

/// work を別スレッドで実行し、終わるまで進み具合の窓を出しておく。
/// 最後まで終わったら true、使う人が「やめる」を押したら false。
/// work は job.stopped()（か job.token）を見て、途中で戻れるようにしておくこと
bool runJob(QWidget *parent, const QString &text, const std::function<void(Job &)> &work);

/// 進み具合の分からない仕事用
bool runBusy(QWidget *parent, const QString &text, const std::function<void(fsx::CancelToken *)> &work);
