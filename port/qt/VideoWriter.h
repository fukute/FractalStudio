// コマを順に受け取って動画ファイルにする（macOS 版 Fractal/VideoWriter.swift に対応）
//
//   Windows   Media Foundation（OS に付いている H.264 / H.265 の変換器）
//   Android   MediaCodec + MediaMuxer（端末の変換器）
//   Linux     ffmpeg コマンド（入っていれば H.264 / H.265 の MP4）
//   それ以外  Motion JPEG の MOV。自分で書くので、どこでも必ず使える（ファイルは大きい）
#pragma once
#include <QString>
#include <cstdint>
#include <memory>

class VideoWriter {
public:
    struct Options {
        QString path;                 // ふつうのファイルの場所（content:// は不可。呼ぶ側で写す）
        int width = 1280, height = 720, fps = 30;
        double quality = 1;           // ビットレートの倍率
        bool hevc = false;

        /// 1 秒あたりのビット数。フラクタルは細かい模様が画面いっぱいに動くので、普通の映像より多くする
        /// （1 画素 1 コマあたり 0.25 ビット。macOS 版と同じ）
        double bitRate() const;
    };

    virtual ~VideoWriter() = default;
    /// rgbx は width×height 個。並びは R,G,B,X
    virtual bool add(const uint32_t *rgbx) = 0;
    /// 書き終える。false なら error() に理由
    virtual bool finish() = 0;
    const QString &error() const { return error_; }
    /// 使っている変換器の名前（H.264 など）
    const QString &codec() const { return codec_; }

    /// この環境で書けるファイルの種類（"mp4" か "mov"）
    static QString extension();
    /// 書き始める。だめなら null（error に理由）。計算のスレッドから呼ぶ
    static std::unique_ptr<VideoWriter> open(const Options &o, QString &error);

protected:
    QString error_, codec_;
};

/// RGBX → NV12（BT.709・映像用の範囲）。w・h は偶数。yStride・uvStride は 1 行のバイト数
void rgbxToNV12(const uint32_t *src, int w, int h, uint8_t *y, int yStride, uint8_t *uv, int uvStride);

// OS ごとの作り方（VideoWriterWin.cpp・VideoWriterAndroid.cpp）
std::unique_ptr<VideoWriter> openSystemVideoWriter(const VideoWriter::Options &o, QString &error);
