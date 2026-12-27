#include "BusyDialog.h"

#include <QDialog>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QThread>
#include <QVBoxLayout>
#include <memory>

#include "Tr.h"

bool runBusy(QWidget *parent, const QString &text, const std::function<void(fsx::CancelToken *)> &work) {
    fsx::CancelToken token;
    std::unique_ptr<QThread> thread(QThread::create([&] { work(&token); }));

    QDialog d(parent);
    d.setWindowTitle(TQ("計算中…"));
    d.setModal(true);
    auto *v = new QVBoxLayout(&d);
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
    QObject::connect(stop, &QPushButton::clicked, &d, [&] {
        token.cancel();
        stop->setEnabled(false);
    });
    QObject::connect(&d, &QDialog::rejected, &d, [&] { token.cancel(); });
    QObject::connect(thread.get(), &QThread::finished, &d, &QDialog::accept);

    thread->start();
    d.exec();
    thread->wait();
    return !token.cancelled();
}
