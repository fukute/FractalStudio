// 計算を別スレッドで回す（macOS 版 Fractal/FractalModel.swift の描画部分に対応）
//
// ・反復回数マップは覚えておき、色だけ変えたときは計算をやり直さない
// ・新しい注文が来たら前の計算を打ち切る
#pragma once
#include <QImage>
#include <QObject>
#include <QString>
#include <memory>

#include "fsx_render.h"
#include "fsx_types.h"

class FractalWorker : public QObject {
    Q_OBJECT
public:
    struct Request {
        fsx::Settings2D settings;
        fsx::Region2D region;
        double baseScale = 3.6;
        fsx::ColorSettings colors;
        std::vector<uint32_t> lut;
        int width = 640;
        int height = 480;
        /// 時間がかかりそうなときは、先に粗い絵を出してから仕上げる
        bool draft = false;
        quint64 serial = 0;
        std::shared_ptr<fsx::CancelToken> token;
    };

    explicit FractalWorker(QObject *parent = nullptr);

    /// 別スレッドから呼ぶ（キューに積まれる）
    void run(const Request &r);

signals:
    void produced(quint64 serial, QImage image, QString status, int method, int digits);
    void failed(quint64 serial, QString message);

private:
    std::string mapKey(const Request &r) const;
    /// 粗い絵を 1 枚出す
    void runDraft(const Request &r);

    fsx::IterationMap map_;
    std::string mapKey_;
    std::unique_ptr<fsx::CompiledFormula> formula_;
    std::string formulaKey_;
    double secPerSample_ = 0;        // 前回、1 点の計算にかかった時間
    double secColorPerSample_ = 0;   // 前回、1 点の着色にかかった時間
    double secDraft_ = 0;            // 前回、粗い絵にかかった時間
    fsx::IterationMap draft_;        // 粗い絵の計算結果（色だけ変えるときに使い回す）
    std::string draftKey_;
};
