// 表示方式ごとの設定の欄（macOS 版 Fractal/FractalView.swift の ReliefSection・Space3DSection・
// BuddhaSection・AnimationSection に対応）
//
// どの欄も、つないだ変数（FractalPane が持つ状態）を直接書き換えて知らせる。
// 外から変数を変えたときは sync() を呼ぶ。
#pragma once
#include <QGroupBox>
#include <functional>
#include <memory>
#include <vector>

#include "FormBuilder.h"
#include "fsx_modes.h"

class QLabel;
class QListWidget;
class QPushButton;

class ReliefPanel : public QGroupBox {
    Q_OBJECT
public:
    ReliefPanel(fsx::ReliefSettings *s, fsx::Camera3D *cam, QWidget *parent = nullptr);
    void sync() { form_->sync(); }

signals:
    void changed();
    void styleChosen(int i);

private:
    std::unique_ptr<FormBuilder> form_;
};

class SpacePanel : public QGroupBox {
    Q_OBJECT
public:
    SpacePanel(fsx::Settings3D *s, fsx::Camera3D *cam, QWidget *parent = nullptr);
    void sync() { form_->sync(); }
    /// GPU の名前（使えないときは理由）を出す
    void refreshDevice();

signals:
    void changed();
    void typeChosen(int i);

private:
    std::unique_ptr<FormBuilder> form_;
    QLabel *device_ = nullptr;
    bool gpu_ = true;
};

class BuddhaPanel : public QGroupBox {
    Q_OBJECT
public:
    explicit BuddhaPanel(fsx::BuddhaSettings *s, QWidget *parent = nullptr);
    void sync() { form_->sync(); }

signals:
    void changed();

private:
    std::unique_ptr<FormBuilder> form_;
};

/// 連続ズーム・動画
class MoviePanel : public QGroupBox {
    Q_OBJECT
public:
    struct State {
        fsx::AnimationSettings *anim;
        fsx::AutoZoomSettings *zoom;
        std::vector<fsx::Region2D> *keys2D;
        std::vector<fsx::Camera3D> *keys3D;
        bool *autoKey;                       // 範囲を囲むたびに追加する
        std::function<fsx::Mode()> mode;
        std::function<double()> baseScale;
        std::function<bool()> pathDiffers;   // 画面に出ている場所と、書き出す経路が離れているか
    };
    explicit MoviePanel(State st, QWidget *parent = nullptr);
    void sync();
    /// キーフレームの一覧と、書き出す経路の説明だけを直す
    void refreshKeys();
    void refreshNotes();
    /// 高精細モードなどの「大きさ・コマ数・画質」の組
    struct Quality { int w, h, ss, fps, blur; double quality; };

signals:
    void addKey();
    void clearKeys();
    void showKey(int i);
    void removeKey(int i);
    void pathToCurrent();
    void quickZoom();
    void autoGenerate(bool thenExport);
    void estimate();
    void exportMovie(bool draft);
    void qualityChosen(MoviePanel::Quality q);

private:
    State st_;
    std::unique_ptr<FormBuilder> form_;
    QListWidget *list_ = nullptr;
    QLabel *speed_ = nullptr, *path_ = nullptr;
    QPushButton *showBtn_ = nullptr, *removeBtn_ = nullptr;
};
