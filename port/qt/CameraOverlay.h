// 絵の右下のアイコンで出し入れする、カメラの距離と視野角のスライダ（Windows / Linux / Android 共通）
//
// macOS・iOS 版（FractalStudio/Fractal/FractalView.swift の CameraSliders）と同じもの。
// 設定を開かずに、絵を見ながら変えられるようにする。出しておくかどうかは次に開いたときも引き継ぐ。
#pragma once
#include <QWidget>
#include <functional>

#include "fsx_modes.h"

class QLabel;
class QSlider;
class QToolButton;

class CameraOverlay : public QObject {
public:
    /// host（絵を出している部品）の右下に重ねる
    explicit CameraOverlay(QWidget *host);

    /// つなぐカメラと、動かせる範囲。カメラの無い表示（平面）では nullptr にして隠す
    void setCamera(fsx::Camera3D *cam, double nearest, double farthest, double fovLo, double fovHi);
    /// 外でカメラが変わったとき、つまみと数字を合わせる
    void sync();

    std::function<void()> onGrab;       // 動かし始めた（ここで注視点を変えてもよい）
    std::function<void()> onChange;     // 値が変わった

protected:
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    void setOpen(bool on);
    void place();
    void distanceMoved(int t);
    void fovMoved(int t);
    /// 距離のつまみの範囲（常用対数）。もっと近づいているときは、そこまで届くように広げる
    void distanceRange(double &lo, double &hi) const;

    QWidget *host_ = nullptr;
    QToolButton *button_ = nullptr;
    QWidget *panel_ = nullptr;
    QLabel *distName_ = nullptr, *fovName_ = nullptr, *distText_ = nullptr, *fovText_ = nullptr;
    QSlider *dist_ = nullptr, *fov_ = nullptr;
    fsx::Camera3D *cam_ = nullptr;
    double near_ = 0.05, far_ = 10, fovLo_ = 10, fovHi_ = 90;
    bool open_ = false, quiet_ = false;
    // 距離のつまみをつかんでいる間の基準
    bool dragging_ = false;
    double lo_ = 0, hi_ = 1, origin_ = 0, distance_ = 1;
};
