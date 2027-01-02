// 絵の右上の ▼ で出し入れする情報（Windows / Linux / Android 共通）
//
// macOS・iOS 版（FractalStudio/Common/PanelLayout.swift の InfoToggleButton と
// CanvasInfoOverlay）と同じ考え方。広い窓では出しておき、狭い窓では隠しておく。
// 一度でも切り替えたら、その状態を次に開いたときも使う。
#pragma once
#include <QString>
#include <QWidget>

class QLabel;
class QToolButton;

/// host（絵を出している部品）の右上に、ボタンと情報を重ねる
class InfoOverlay : public QObject {
public:
    explicit InfoOverlay(QWidget *host);

    /// 狭い画面向けの振る舞いにするか（まだ切り替えていないときの出し方が変わる）
    void setCompact(bool on);
    void setOpen(bool on);
    bool isOpen() const { return open_; }

    /// 状態（いちばん上・黄色）、座標、計算方式
    void setStatus(const QString &s);
    void setRegion(const QString &s);
    void setMethod(const QString &s);
    /// 進み具合（0〜1、負なら出さない）。情報を隠していても、▼ の隣に出す
    void setProgress(double p);
    /// ▼ の左に別のボタンを置くとき、その部品（進み具合はさらに左に出す）
    void setNeighbor(QWidget *w) { neighbor_ = w; place(); }

protected:
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    void refresh();
    void place();
    void placePercent();

    QWidget *host_ = nullptr;
    QWidget *neighbor_ = nullptr;
    QToolButton *button_ = nullptr;
    QLabel *label_ = nullptr;
    QLabel *percent_ = nullptr;
    QString status_, region_, method_;
    bool compact_ = false;
    bool open_ = true;
    bool chosen_ = false;   // 使う人が自分で切り替えたか
};
