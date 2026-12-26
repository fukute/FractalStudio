// 設定パネルの出し方（Windows / Linux / Android 共通）
//
// macOS・iOS 版（FractalStudio/Common/PanelLayout.swift）と同じ考え方で作ってある。
//
//   広いとき：左に設定パネルを並べて置く。境目はつまんで動かせる
//   狭いとき：絵を全面に使い、設定は絵の上に重ねて左から引き出す
//
// どちらの場合も、出し入れは絵の左上のアイコン 1 つで行う。
#pragma once
#include <QToolButton>
#include <QWidget>

class QSplitter;

/// 引き出しの後ろに敷く幕。触ると閉じる
class DrawerScrim : public QWidget {
    Q_OBJECT
public:
    explicit DrawerScrim(QWidget *parent = nullptr);

signals:
    void tapped();

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;
};

class DrawerLayout : public QWidget {
    Q_OBJECT
public:
    /// panel と content の持ち主はこの widget になる
    DrawerLayout(QWidget *panel, QWidget *content,
                 int panelWidth, int contentMinWidth, QWidget *parent = nullptr);

    /// 狭い画面向けの振る舞いにするか。
    /// 見えていないタブは大きさが変わらないので、窓の側から教えてもらう
    void setCompact(bool on);
    bool isCompact() const { return compact_; }

    void setOpen(bool on);
    bool isOpen() const { return open_; }

    /// 絵の左上に重ねるボタン（content の子になっている）
    QToolButton *toggleButton() const { return button_; }

signals:
    void openChanged(bool open);

protected:
    void resizeEvent(QResizeEvent *e) override;

private:
    void applyLayout();
    void placeOverlay();
    void positionButton();

    QSplitter *splitter_ = nullptr;
    QWidget *panel_ = nullptr;
    QWidget *content_ = nullptr;
    DrawerScrim *scrim_ = nullptr;
    QToolButton *button_ = nullptr;

    int panelWidth_ = 380;
    int contentMinWidth_ = 420;
    bool compact_ = false;
    bool open_ = true;
};
