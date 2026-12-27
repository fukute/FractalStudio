// 絵を映す場所（macOS 版 Fractal/CanvasView.swift、iOS 版 CanvasViewTouch.swift に対応）
//
// 動かしている間は、いまの絵をそのまま動かす・拡大して見せる（計算はしない）。
// 手を離したときに 1 回だけ「どこの点が、どこへ、何倍で動いたか」を外に伝える。
// 実際の座標計算は多倍長で持っている側（FractalPane）が行う。新しい絵が届くまでは、
// 動かした位置のまま見せておく。
//
//   マウス   ドラッグで移動、ホイールで拡大縮小、ダブルクリックで 2 倍（macOS 版と同じ）
//   指       1 本・2 本でなぞって移動、つまんで拡大縮小（指の間の点を中心に）、
//            ダブルタップで 2 倍、2 本指タップで 1/2、長押しで点を拾う
#pragma once
#include <QElapsedTimer>
#include <QImage>
#include <QPoint>
#include <QTimer>
#include <QTransform>
#include <QWidget>

class ImageView : public QWidget {
    Q_OBJECT
public:
    explicit ImageView(QWidget *parent = nullptr);

    void setImage(const QImage &img);
    const QImage &image() const { return img_; }

    /// 手元だけで拡大する（自然物の下見用）。計算はやり直さず、絵を拡大して細かい所を見る
    void setLocalZoom(bool on) { local_ = on; }
    void resetLocalZoom();

signals:
    /// from にあった点を to へ動かし、factor 倍に拡大した。
    /// 位置は絵の幅・高さに対する割合（0〜1、左上が原点）
    void moved(QPointF from, QPointF to, double factor);
    /// 画素をつまむ（ジュリア集合の c を拾う、核を探すなど）
    void picked(double u, double v, Qt::KeyboardModifiers mods);
    void sizeChanged(int w, int h);

protected:
    bool event(QEvent *e) override;
    void paintEvent(QPaintEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void mouseDoubleClickEvent(QMouseEvent *e) override;
    void wheelEvent(QWheelEvent *e) override;
    void resizeEvent(QResizeEvent *e) override;

private:
    QRectF drawRect() const;
    QPointF toUV(const QPointF &p) const;
    static QTransform scaling(double k, const QPointF &about);

    /// 動かした分を確定して、外に伝える。grip は手元の点（この点を基準にする）
    void commit(const QPointF &grip);
    void zoomAt(const QPointF &p, double factor);
    void clampLocal();

    bool touch(class QTouchEvent *e);
    void endTouch(bool cancelled);

    QImage img_;
    QTransform live_;       // いま動かしている分
    QTransform held_;       // 確定したが、新しい絵がまだ届いていない分
    QTransform localView_;  // 手元だけの拡大
    bool local_ = false;

    // マウス
    bool dragging_ = false;
    bool moved_ = false;
    QPointF pressPos_;
    int wheelAcc_ = 0;

    // 指
    int fingers_ = 0;       // いま触れている本数
    int maxFingers_ = 0;    // この操作で使った最大の本数
    bool touchMoved_ = false;
    bool holdFired_ = false;
    QPointF startPos_;
    QPointF grip_;          // 指の間の点
    double spread_ = 0;     // 指の開き
    QElapsedTimer touchTime_;
    QTimer hold_;
    QElapsedTimer lastTap_;
    QPointF lastTapPos_;
};
