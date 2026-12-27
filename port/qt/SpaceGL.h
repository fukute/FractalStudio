// 立体フラクタルを GPU で描く（macOS 版 Fractal/Renderer3D.swift の Metal にあたるもの）
//
// OpenGL 3.3 か OpenGL ES 3.0 があれば動く。Windows・Linux・Android のどれでも、
// Qt Gui に入っている機能だけで足りる。描き方（shared/space3d.glsl）は CPU 版と共通で、
// GPU が使えない・途中で失敗したときは自動で CPU に切り替わる。
//
// OpenGL は 1 つのスレッドからしか使えないので、専用のスレッドに仕事を頼む形にしてある。
// render() はどのスレッドから呼んでもよい（画面のスレッドからは呼ばないこと）。
#pragma once
#include <QMutex>
#include <QObject>
#include <QString>
#include <QThread>
#include <memory>

#include "fsx_space.h"

class QOffscreenSurface;

class SpaceGL : public fsx::SpaceRenderer {
public:
    static SpaceGL &shared();
    ~SpaceGL() override;

    /// 画面のスレッドで 1 回呼んでおく（描画先の用意だけ。GPU の準備は初めて描くときに行う）
    void prepare();
    /// アプリを終えるときに呼ぶ
    void shutdown();

    bool render(const fsx::SpaceParams &p, const std::vector<float> &grad, fsx::CancelToken *token,
                fsx::SpaceImage &out) override;
    const char *methodName() const override { return usedGPU_ ? "GPU レイマーチング" : "CPU レイマーチング"; }

    /// GPU を使うか（使う人が切れるようにしてある）
    void setEnabled(bool on) { enabled_ = on; }
    bool enabled() const { return enabled_; }
    /// CPU で OpenGL のふりをしているもの（SwiftShader など）でも使う。確認用
    void setForced(bool on) { force_ = on; }
    /// GPU の名前と、使えないときの理由。まだ試していなければ空
    QString deviceName() const;
    QString failure() const;

    /// シェーダの全文。main の中身を差し替えて調べられるようにしてある（確認用）
    static QByteArray fragmentSource(const QByteArray &version, const QByteArray &mainBody = QByteArray());

private:
    SpaceGL() = default;
    struct Impl;
    bool renderGL(const fsx::SpaceParams &p, const std::vector<float> &grad, fsx::CancelToken *token, fsx::SpaceImage &out);

    QThread thread_;
    QObject *host_ = nullptr;             // 専用スレッドに住む、仕事の受け口
    QOffscreenSurface *surface_ = nullptr;
    std::unique_ptr<Impl> gl_;
    QMutex busy_;                         // 描くのは一度に 1 枚
    mutable QMutex info_;
    QString device_, failure_;
    bool force_ = false;
    volatile bool enabled_ = true, broken_ = false, usedGPU_ = false;
};
