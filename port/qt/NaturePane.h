// 自然物フラクタルの画面（macOS 版 Nature/NatureView.swift に対応）
#pragma once
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QSpinBox>
#include <QThread>
#include <QTimer>
#include <QWidget>
#include <map>
#include <memory>

#include "Controls.h"
#include "ImageView.h"
#include "fsx_library.h"
#include "fsx_nature.h"
#include "fsx_render.h"

class DrawerLayout;

/// 別スレッドで自然物を描く
class NatureWorker : public QObject {
    Q_OBJECT
public:
    struct Request {
        fsx::NaturePreset preset;
        std::map<std::string, double> values;
        std::vector<fsx::RGB> palette;
        int width = 640;
        int height = 480;
        /// 時間がかかりそうなときは、先に小さく描いて見せる
        bool draft = false;
        quint64 serial = 0;
        std::shared_ptr<fsx::CancelToken> token;
    };
    void run(const Request &r);

private:
    QImage render(const Request &r, int w, int h) const;

signals:
    void produced(quint64 serial, QImage image, QString status);
};

class NaturePane : public QWidget {
    Q_OBJECT
public:
    explicit NaturePane(QWidget *parent = nullptr);
    ~NaturePane() override;

    fsx::Snapshot snapshot() const;
    void applySnapshot(const fsx::Snapshot &s);
    QImage currentImage() const { return view_->image(); }

public:
    /// 細い画面向けに、パネルを下に回す
    void setCompact(bool on);
    DrawerLayout *drawer() const { return drawer_; }
    /// 計算を打ち切る（終わるとき）
    void stop() { debounce_->stop(); if (token_) token_->cancel(); }

public slots:
    void saveHighRes();
    void scheduleRender();

signals:
    void statusChanged(const QString &text);
    /// 使う人に必ず伝えたいこと（保存できた、など）
    void notice(const QString &text);
    /// 絵の上の「お気に入りに追加」が押された
    void favoriteRequested();

protected:
    void showEvent(QShowEvent *e) override;

private slots:
    void onProduced(quint64 serial, QImage image, QString status);

private:
    QWidget *buildPanel();
    void rebuildList();
    void selectPreset(const std::string &id);
    void rebuildParams();
    void rebuildPalette();
    void pushToWorker();

    ImageView *view_ = nullptr;
    class DrawerLayout *drawer_ = nullptr;
    QLabel *statusLabel_ = nullptr;
    QLabel *nameLabel_ = nullptr;
    ChoiceBox *categoryBox_ = nullptr;
    QLineEdit *searchEdit_ = nullptr;
    QListWidget *list_ = nullptr;
    QWidget *paramHost_ = nullptr;
    QWidget *paletteHost_ = nullptr;
    QSpinBox *outWidthSpin_ = nullptr;
    QSpinBox *outHeightSpin_ = nullptr;

    const fsx::NaturePreset *preset_ = nullptr;
    std::map<std::string, double> values_;
    std::vector<fsx::RGB> palette_;
    std::vector<ParamSlider *> sliders_;

    QThread *thread_ = nullptr;
    NatureWorker *worker_ = nullptr;
    QTimer *debounce_ = nullptr;
    quint64 serial_ = 0;
    quint64 shown_ = 0;
    std::shared_ptr<fsx::CancelToken> token_;
    uint64_t colorSeed_ = 777;
    bool loading_ = false;
    bool pending_ = false;   // 見えていない間に頼まれた描画がある
};
