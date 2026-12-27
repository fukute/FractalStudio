#include "BusyDialog.h"

#include <QDialog>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QThread>
#include <QTimer>
#include <QVBoxLayout>
#include <memory>

#include "Tr.h"

void Job::setText(const QString &s) { QMutexLocker l(&m_); text_ = s; textNew_ = true; }
void Job::setProgress(double p) { QMutexLocker l(&m_); progress_ = p; }
void Job::setPreview(const QImage &img) { QMutexLocker l(&m_); preview_ = img; previewNew_ = true; }

bool runJob(QWidget *parent, const QString &text, const std::function<void(Job &)> &work) {
    Job job;
    std::unique_ptr<QThread> thread(QThread::create([&] { work(job); }));

    QDialog d(parent);
    d.setWindowTitle(TQ("計算中…"));
    d.setModal(true);
    d.setMinimumWidth(280);
    auto *v = new QVBoxLayout(&d);
    auto *view = new QLabel(&d);
    view->setAlignment(Qt::AlignCenter);
    view->hide();
    v->addWidget(view);
    auto *lb = new QLabel(text, &d);
    lb->setWordWrap(true);
    v->addWidget(lb);
    auto *bar = new QProgressBar(&d);
    bar->setRange(0, 0);
    bar->setTextVisible(false);
    v->addWidget(bar);
    auto *stop = new QPushButton(TQ("やめる"), &d);
    v->addWidget(stop);

    // 窓を閉じるのは、計算が本当に止まってから（途中のデータを使っているため）
    auto cancel = [&] {
        job.token.cancel();
        stop->setEnabled(false);
    };
    QObject::connect(stop, &QPushButton::clicked, &d, cancel);
    QObject::connect(&d, &QDialog::rejected, &d, cancel);
    QObject::connect(thread.get(), &QThread::finished, &d, &QDialog::accept);

    // 経過は 0.1 秒おきに見に行く（別スレッドから部品に触らないため）
    QTimer tick;
    QObject::connect(&tick, &QTimer::timeout, &d, [&] {
        QMutexLocker l(&job.m_);
        if (job.progress_ >= 0) {
            bar->setRange(0, 1000);
            bar->setValue(int(job.progress_ * 1000));
        }
        if (job.textNew_) { lb->setText(job.text_); job.textNew_ = false; }
        if (job.previewNew_) {
            job.previewNew_ = false;
            // 電話でもはみ出さない大きさにする
            const QSize room = parent ? parent->window()->size() : QSize(640, 480);
            const QSize box(qMin(480, room.width() - 60), qMin(480, room.height() / 2));
            const bool first = view->isHidden();
            view->setPixmap(QPixmap::fromImage(job.preview_.scaled(box, Qt::KeepAspectRatio, Qt::SmoothTransformation)));
            view->show();
            if (first) d.adjustSize();
        }
    });
    tick.start(100);

    thread->start();
    // 途中で窓を閉じられても、止まるまで待つ
    while (thread->isRunning()) d.exec();
    thread->wait();
    return !job.stopped();
}

bool runBusy(QWidget *parent, const QString &text, const std::function<void(fsx::CancelToken *)> &work) {
    return runJob(parent, text, [&](Job &j) { work(&j.token); });
}
