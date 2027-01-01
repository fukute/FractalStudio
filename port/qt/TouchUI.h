// 指で使う画面（Android）のための補助
//
// 画面の作りは Windows / Linux と同じで、ここにあるものだけが違う。
//   ・部品を指で押しやすい大きさにする（TouchStyle）
//   ・一覧や設定を指でなぞって動かせるようにする
//   ・ファイルの読み書きを、Android の「content://」形式の場所でも動くようにする
//
// Linux でも環境変数 FSX_TOUCH=1 を付けて起動すると、同じ見た目と操作で確かめられる。
#pragma once
#include <QDialog>
#include <QImage>
#include <QProxyStyle>
#include <QString>
#include <vector>

class QAbstractScrollArea;
class QComboBox;
class QLayout;
class QSlider;

/// 指で使う画面か
bool isTouchUI();

/// Fusion を元に、部品を指の大きさに合わせたもの
class TouchStyle : public QProxyStyle {
public:
    TouchStyle();
    int pixelMetric(PixelMetric m, const QStyleOption *o = nullptr, const QWidget *w = nullptr) const override;
    int styleHint(StyleHint h, const QStyleOption *o = nullptr, const QWidget *w = nullptr,
                  QStyleHintReturn *r = nullptr) const override;
    void polish(QWidget *w) override;
    using QProxyStyle::polish;
    void drawComplexControl(ComplexControl c, const QStyleOptionComplex *o, QPainter *p,
                            const QWidget *w = nullptr) const override;
    QSize sizeFromContents(ContentsType t, const QStyleOption *o, const QSize &s, const QWidget *w = nullptr) const override;
};

/// 指で使う画面のための、アプリ全体の設定（main の最初に 1 回呼ぶ。指で使う画面でなければ何もしない）
void setupTouchApp();

/// ボタンを並べる。ふつうは横 1 列、指で使う画面では 2 個ずつにして引き出しの幅に収める
QLayout *buttonRow(const std::vector<QWidget *> &buttons);

/// 指でなぞって動かせるようにする（指で使う画面でなければ何もしない）
void enableFingerScroll(QAbstractScrollArea *area);
/// 選択肢の一覧も指でなぞれるようにする
void enableFingerScroll(QComboBox *box);

/// PNG で書き出す。Android の「名前を付けて保存」で選んだ場所（content://…）にも書ける
bool writePNG(const QImage &img, const QString &path);
/// 保存の途中でやめた・失敗したとき、Android が先に作った中身の無いファイルを片づける
void discardEmpty(const QString &path);
/// 名前に拡張子が無ければ付ける（Linux の保存画面は自動では付けない）。content://… はそのまま
QString withSuffix(const QString &path, const QString &ext);
/// ファイルの中身をそのまま写す（content://… も可）
bool copyFileBytes(const QString &from, const QString &to);

/// 色えらび。QColorDialog は幅が 500 以上あってスマートフォンに収まらないので、
/// 色相・鮮やかさ・明るさの 3 本のスライダで選ぶ
class SmallColorDialog : public QDialog {
public:
    SmallColorDialog(const QColor &c, QWidget *parent = nullptr);
    QColor color() const;

private:
    void refresh();
    QSlider *h_ = nullptr, *s_ = nullptr, *v_ = nullptr;
    QWidget *preview_ = nullptr;
};
