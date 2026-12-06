// 絵を映す場所（macOS 版 Fractal/CanvasView.swift に対応）
//
// ドラッグで平行移動、ホイールで拡大縮小。どちらも「画像の何割動いたか」で
// 外に伝える。実際の座標計算は多倍長で持っている側（FractalPane）が行う。
#pragma once
#include <QImage>
#include <QPoint>
#include <QWidget>

class ImageView : public QWidget {
    Q_OBJECT
public:
    explicit ImageView(QWidget *parent = nullptr);

    void setImage(const QImage &img);
    const QImage &image() const { return img_; }

    /// 枠に合わせて縮小して表示する（既定）。false で等倍
    void setFitToWindow(bool on);
    bool fitToWindow() const { return fit_; }

    void setZoomFactor(double z);
    double zoomFactor() const { return zoom_; }

signals:
    /// 画像の幅・高さに対する割合で、表示をどれだけずらしたか
    void panned(double dxFrac, double dyFrac);
    /// factor 倍に拡大（<1 は縮小）。u,v は注視点（0..1、左上が原点）
    void zoomed(double factor, double u, double v);
    /// 画素をつまむ（ジュリア集合の c を拾う、核を探すなど）
    void picked(double u, double v, Qt::KeyboardModifiers mods);
    void sizeChanged(int w, int h);

protected:
    bool event(QEvent *e) override;
    void paintEvent(QPaintEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void wheelEvent(QWheelEvent *e) override;
    void resizeEvent(QResizeEvent *e) override;

private:
    QRect drawRect() const;
    bool toImageUV(const QPoint &p, double &u, double &v) const;
    bool handlePinch(class QPinchGesture *g);

    QImage img_;
    bool fit_ = true;
    double zoom_ = 1.0;
    bool dragging_ = false;
    bool moved_ = false;
    QPoint pressPos_;
    QPoint lastPos_;
    QPoint dragOffset_;
    int wheelAcc_ = 0;
    double pinchAcc_ = 1.0;   // つまむ操作の倍率をためる
};
