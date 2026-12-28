// 絵を映す場所（macOS 版 Fractal/CanvasView.swift、iOS 版 CanvasViewTouch.swift に対応）
//
// 動かしている間は、いまの絵をそのまま動かす・拡大して見せる（計算はしない）。
// 手を離したときに 1 回だけ「どこの点が、どこへ、何倍で動いたか」を外に伝える。
// 実際の座標計算は多倍長で持っている側（FractalPane）が行う。新しい絵が届くまでは、
// 動かした位置のまま見せておく。
//
//   マウス   macOS 版と同じ（⌘ は Ctrl）。
//            平面・ブッダブロ  ドラッグで囲んで拡大、右ドラッグ・Ctrl + ドラッグで移動、
//                              右クリック・Shift + クリックで縮小
//            高低差            ドラッグで囲んで拡大、Shift + ドラッグで回転、右ドラッグで移動、右クリックで縮小
//            立体              ドラッグで回転、Shift + ドラッグで囲んで近づく、右ドラッグで移動、右クリックで離れる
//            共通              ホイールで拡大縮小、ダブルクリックで 2 倍（立体を除く）、esc で取り消し
//   指       1 本・2 本でなぞって移動、つまんで拡大縮小（指の間の点を中心に）、
//            ダブルタップで 2 倍、2 本指タップで 1/2、長押しで点を拾う
//
// 高低差・立体では、1 本指が「向きを変える」になる。
//   高低差   2 本指・右ドラッグ・ホイールは平面と同じく絵を動かして見せ、離したときに計算する
//   立体     2 本指でも絵は動かさず、その都度「何割動いた・何倍になった」を伝えて描き直してもらう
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
    void setLocalZoom(bool on);
    void resetLocalZoom();

    /// 操作のしかた
    enum class Kind { Plane, Relief, Space };
    void setKind(Kind k);
    Kind kind() const { return kind_; }

signals:
    /// from にあった点を to へ動かし、factor 倍に拡大した。
    /// 位置は絵の幅・高さに対する割合（0〜1、左上が原点）。
    /// onImage は、いま出ている絵の中での from の位置（前の操作の絵がまだ届いていないと from と違う）
    void moved(QPointF from, QPointF to, double factor, QPointF onImage);
    /// 範囲を囲んだ。from を画面の中央（to）へ、factor 倍に。値の意味は moved と同じ
    void areaSelected(QPointF from, QPointF to, double factor, QPointF onImage);
    /// esc でドラッグを取り消した
    void dragCancelled();
    /// 向きを変える（動いた点の数）
    void orbit(double dx, double dy);
    /// 立体：つかんだ点（離すまで基準にする）
    void grabbed(double u, double v);
    /// 立体：画面の何割動いたか
    void panned(double dx, double dy);
    /// 立体：目からの距離を factor 倍にする。atGrip ならつかんだ点へ、違えば注視点へ
    void dollied(double factor, bool atGrip);
    /// 高低差・立体で、右クリック（縮小）
    void zoomedOut();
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
    void keyPressEvent(QKeyEvent *e) override;
    void resizeEvent(QResizeEvent *e) override;

private:
    QRectF drawRect() const;
    QPointF toUV(const QPointF &p) const;
    static QTransform scaling(double k, const QPointF &about);

    /// 動かした分を確定して、外に伝える。grip は手元の点（この点を基準にする）。area なら囲んで拡大した
    void commit(const QPointF &grip, bool area = false);
    /// 囲んだ範囲。表示の縦横比を保つ
    QRectF selection() const;
    void zoomToSelection();
    void updateCursor();
    void zoomAt(const QPointF &p, double factor);
    void clampLocal();

    bool touch(class QTouchEvent *e);
    void shiftBy(const QPointF &d);
    void endTouch(bool cancelled);

    QImage img_;
    QTransform live_;       // いま動かしている分
    QTransform held_;       // 確定したが、新しい絵がまだ届いていない分
    QTransform localView_;  // 手元だけの拡大
    bool local_ = false;
    Kind kind_ = Kind::Plane;

    // マウス
    enum class Drag { None, Select, Pan, Orbit };
    Drag drag_ = Drag::None;
    Qt::MouseButton button_ = Qt::NoButton;   // ドラッグを始めたボタン
    bool moved_ = false;
    QPointF pressPos_;
    QPointF lastPos_;
    int wheelAcc_ = 0;

    // 指
    int fingers_ = 0;       // いま触れている本数
    int maxFingers_ = 0;    // この操作で使った最大の本数
    bool touchMoved_ = false;
    bool holdFired_ = false;
    bool grabbed_ = false;  // 立体：つかんだ点を伝えたか
    QPointF startPos_;
    QPointF grip_;          // 指の間の点
    double spread_ = 0;     // 指の開き
    QElapsedTimer touchTime_;
    QTimer hold_;
    QElapsedTimer lastTap_;
    QPointF lastTapPos_;
};
