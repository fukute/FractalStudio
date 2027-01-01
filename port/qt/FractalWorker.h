// 計算を別スレッドで回す（macOS 版 Fractal/FractalModel.swift の描画部分に対応）
//
// ・重い計算の結果（反復回数マップ・地形・ブッダブロの蓄積）は覚えておき、
//   色や光だけ変えたときは計算をやり直さない
// ・新しい注文が来たら前の計算を打ち切る
// ・時間がかかるものは、先に粗い絵を出してから仕上げる
#pragma once
#include <QElapsedTimer>
#include <QImage>
#include <QObject>
#include <QString>
#include <memory>

#include "fsx_scene.h"

/// 立体の絵に付いてくる、目からの距離。どの点を触ったかを調べるのに使う
struct DepthMap {
    std::vector<float> depth;
    int width = 0, height = 0;
    fsx::Camera3D camera;
};

/// できた絵 1 枚
struct RenderResult {
    quint64 serial = 0;
    fsx::Mode mode = fsx::Mode::Plane;
    QImage image;                 // 空なら、絵はそのままで文だけ変える
    QString status, method;       // method が空なら変えない
    double progress = -1;         // 0〜1。負なら出さない
    std::shared_ptr<const fsx::ReliefData> relief;
    std::shared_ptr<const DepthMap> depth;
};
Q_DECLARE_METATYPE(RenderResult)

class FractalWorker : public QObject {
    Q_OBJECT
public:
    struct Request {
        fsx::Scene scene;
        std::vector<uint32_t> lut;
        int width = 640;
        int height = 480;
        /// 平面：時間がかかりそうなときは、先に粗い絵を出してから仕上げる
        bool draft = false;
        /// 向きを変えている最中。粗い絵だけを描く
        bool interacting = false;
        int quickPixels = 500000;      // 粗い絵の画素数
        double reliefCells = 24e6;     // 地形の点の数の上限
        quint64 serial = 0;
        std::shared_ptr<fsx::CancelToken> token;

        bool stopped() const { return token && token->cancelled(); }
    };

    explicit FractalWorker(QObject *parent = nullptr);

    /// 別スレッドから呼ぶ（キューに積まれる）
    void run(const Request &r);

signals:
    void produced(const RenderResult &r);
    void failed(quint64 serial, QString message);

private:
    bool prepareFormula(const Request &r);
    static std::string mapKey(const Request &r);
    static std::string terrainKey(const Request &r, const std::string &map);
    void emitImage(const Request &r, const std::vector<uint32_t> &px, int w, int h, const QString &status, RenderResult extra);

    void runPlane(const Request &r);
    /// 粗い絵を 1 枚出す
    void runDraft(const Request &r);
    void runRelief(const Request &r);
    void runSpace(const Request &r);
    void runBuddha(const Request &r);

    QElapsedTimer timer_;
    std::unique_ptr<fsx::CompiledFormula> formula_;
    std::string formulaKey_;

    // 平面
    fsx::IterationMap map_;
    std::string mapKey_;
    double secPerSample_ = 0;        // 前回、1 点の計算にかかった時間
    double secColorPerSample_ = 0;   // 前回、1 点の着色にかかった時間
    double secDraft_ = 0;            // 前回、粗い絵にかかった時間
    fsx::IterationMap draft_;        // 粗い絵の計算結果（色だけ変えるときに使い回す）
    std::string draftKey_;

    // 高低差
    fsx::IterationMap reliefMap_;
    std::string reliefMapKey_;
    std::vector<fsx::IterationMap> outerMaps_;          // まわりの地形の反復計算（reliefMap_ と同じ設定のもの）
    std::shared_ptr<const fsx::ReliefData> terrain_;
    std::string terrainKey_;
    std::shared_ptr<const fsx::ReliefData> window_;     // 見えている所だけの細かい地形（terrain_ から作ったもの）
    double secReliefPixel_ = 0;      // 前回、粗い絵の 1 画素にかかった時間

    // 立体
    double secSpacePixel_ = 0;

    // ブッダブロ
    std::unique_ptr<fsx::BuddhaSession> buddha_;
    std::string buddhaKey_;
};
