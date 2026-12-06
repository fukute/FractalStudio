// 言語の切り替え
//
// 文字を出すときに T() で訳す作りなので、言語を変えたら画面の文字を
// もう一度並べ直す必要がある。Qt の tr() ／ .ts は使わない。
// 対訳表は macOS 版と同じものを共有している（shared/fsx_l10n*）。
//
// 使い方
//     auto *lb = new QLabel;
//     trSet(lb, "反復回数");           // いま訳して入れ、言語が変わったら入れ直す
//     trSet(lb, "%d 回", [=]{ return n; });  のような可変部は TF() を直接使う
#pragma once
#include <QAction>
#include <QCheckBox>
#include <QGroupBox>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QString>
#include <QWidget>
#include <functional>
#include <vector>

#include "fsx_l10n.h"

/// 日本語のキーを訳して QString にする
inline QString TQ(const char *ja) { return QString::fromUtf8(fsx::T(ja)); }
inline QString TQ(const QString &ja) { return QString::fromUtf8(fsx::T(ja.toUtf8().constData())); }
inline QString TQ(const std::string &ja) { return QString::fromUtf8(fsx::T(ja.c_str())); }

/// 言語が変わったときにやり直す処理をまとめて覚えておく
class Retranslator {
public:
    static Retranslator &shared();

    /// owner が生きているあいだだけ apply を呼ぶ
    void add(QObject *owner, std::function<void()> apply);
    void runAll();

private:
    struct Entry {
        QPointer<QObject> owner;
        std::function<void()> apply;
    };
    std::vector<Entry> entries_;
};

/// 登録して、いますぐ 1 回適用する
template <typename F>
inline void trWatch(QObject *owner, F apply) {
    apply();
    Retranslator::shared().add(owner, std::function<void()>(apply));
}

// よく使う組み合わせ
inline void trSet(QLabel *w, const char *ja) { trWatch(w, [w, ja] { w->setText(TQ(ja)); }); }
inline void trSet(QPushButton *w, const char *ja) { trWatch(w, [w, ja] { w->setText(TQ(ja)); }); }
inline void trSet(QCheckBox *w, const char *ja) { trWatch(w, [w, ja] { w->setText(TQ(ja)); }); }
inline void trSet(QGroupBox *w, const char *ja) { trWatch(w, [w, ja] { w->setTitle(TQ(ja)); }); }
inline void trSet(QAction *a, const char *ja) { trWatch(a, [a, ja] { a->setText(TQ(ja)); }); }

inline void trTip(QWidget *w, const char *ja) { trWatch(w, [w, ja] { w->setToolTip(TQ(ja)); }); }
