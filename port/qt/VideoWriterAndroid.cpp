// Android の動画書き出し（NDK の MediaCodec と MediaMuxer）。ほかの OS では中身が空になる
#include <QtGlobal>
#ifdef Q_OS_ANDROID

#include "VideoWriter.h"

#include <fcntl.h>
#include <media/NdkMediaCodec.h>
#include <media/NdkMediaFormat.h>
#include <media/NdkMediaMuxer.h>
#include <unistd.h>

#include <algorithm>
#include <cstring>
#include <vector>

namespace {

enum { kPlanar = 19, kSemiPlanar = 21 };       // COLOR_FormatYUV420Planar / SemiPlanar

class MediaCodecWriter : public VideoWriter {
public:
    bool start(const Options &o) {
        o_ = o;
        fd_ = ::open(o.path.toUtf8().constData(), O_CREAT | O_TRUNC | O_RDWR, 0644);
        if (fd_ < 0) { error_ = QString("open: %1").arg(strerror(errno)); return false; }
        if (o.hevc && begin("video/hevc")) codec_ = "H.265";
        else if (begin("video/avc")) codec_ = "H.264";
        else {
            if (error_.isEmpty()) error_ = "この大きさ・画質に対応した変換器がありません";
            return false;
        }
        muxer_ = AMediaMuxer_new(fd_, AMEDIAMUXER_OUTPUT_FORMAT_MPEG_4);
        if (!muxer_) { error_ = "AMediaMuxer"; return false; }
        return true;
    }

    ~MediaCodecWriter() override {
        close();
        if (fd_ >= 0) ::close(fd_);
    }

    bool add(const uint32_t *px) override {
        // 変換器が受け取れるようになるまで、できた分を書き出しながら待つ
        for (int tries = 0; tries < 2000; tries++) {
            if (!drain(false)) return false;
            const ssize_t i = AMediaCodec_dequeueInputBuffer(codecPtr_, 10000);
            if (i < 0) continue;
            size_t cap = 0;
            uint8_t *d = AMediaCodec_getInputBuffer(codecPtr_, size_t(i), &cap);
            if (!layout_) readLayout();
            const size_t ySize = size_t(stride_) * slice_, need = ySize + size_t(stride_) * ((o_.height + 1) / 2);
            if (!d || cap < size_t(stride_) * slice_ + size_t(stride_) * (o_.height / 2 - 1) + size_t(o_.width)) {
                error_ = QString("入力の大きさが合いません（%1 < %2）").arg(cap).arg(need);
                return false;
            }
            if (color_ == kPlanar) {
                uv_.resize(size_t(o_.width) * (o_.height / 2));
                rgbxToNV12(px, o_.width, o_.height, d, stride_, uv_.data(), o_.width);
                uint8_t *u = d + ySize, *v = u + size_t(stride_ / 2) * (slice_ / 2);
                for (int y = 0; y < o_.height / 2; y++)
                    for (int x = 0; x < o_.width / 2; x++) {
                        u[size_t(y) * (stride_ / 2) + x] = uv_[size_t(y) * o_.width + 2 * x];
                        v[size_t(y) * (stride_ / 2) + x] = uv_[size_t(y) * o_.width + 2 * x + 1];
                    }
            } else {
                rgbxToNV12(px, o_.width, o_.height, d, stride_, d + ySize, stride_);
            }
            const int64_t t = int64_t(n_++) * 1000000 / o_.fps;
            return ok(AMediaCodec_queueInputBuffer(codecPtr_, size_t(i), 0, std::min(cap, need), uint64_t(t), 0), "queueInputBuffer");
        }
        error_ = "変換器が応答しません";
        return false;
    }

    bool finish() override {
        for (int tries = 0; tries < 1000; tries++) {
            const ssize_t i = AMediaCodec_dequeueInputBuffer(codecPtr_, 10000);
            if (i >= 0) {
                AMediaCodec_queueInputBuffer(codecPtr_, size_t(i), 0, 0, uint64_t(int64_t(n_) * 1000000 / o_.fps),
                                             AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM);
                break;
            }
            if (!drain(false)) return false;
        }
        const bool good = drain(true);
        const bool stopped = started_ && AMediaMuxer_stop(muxer_) == AMEDIA_OK;
        started_ = false;
        close();
        if (good && !stopped) error_ = "ファイルを閉じられませんでした";
        return good && stopped;
    }

private:
    bool ok(media_status_t s, const char *what) {
        if (s == AMEDIA_OK) return true;
        error_ = QString("%1 (%2)").arg(what).arg(int(s));
        return false;
    }

    /// 変換器を用意する。色の並びとビットレートは端末によって受け付けないものがあるので、順に試す
    bool begin(const char *mime) {
        for (double rate : {o_.bitRate(), o_.bitRate() / 2, o_.bitRate() / 4})
            for (int color : {int(kSemiPlanar), int(kPlanar)}) {
                AMediaCodec *c = AMediaCodec_createEncoderByType(mime);
                if (!c) return false;
                AMediaFormat *f = AMediaFormat_new();
                AMediaFormat_setString(f, AMEDIAFORMAT_KEY_MIME, mime);
                AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_WIDTH, o_.width);
                AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_HEIGHT, o_.height);
                AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_BIT_RATE, int32_t(rate));
                AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_FRAME_RATE, o_.fps);
                AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_I_FRAME_INTERVAL, 2);
                AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_COLOR_FORMAT, color);
                AMediaFormat_setInt32(f, "color-standard", 1);     // BT.709
                AMediaFormat_setInt32(f, "color-transfer", 3);     // SDR
                AMediaFormat_setInt32(f, "color-range", 2);        // 映像用の範囲
                const bool good = AMediaCodec_configure(c, f, nullptr, nullptr, AMEDIACODEC_CONFIGURE_FLAG_ENCODE) == AMEDIA_OK &&
                                  AMediaCodec_start(c) == AMEDIA_OK;
                AMediaFormat_delete(f);
                if (good) {
                    codecPtr_ = c;
                    color_ = color;
                    return true;
                }
                AMediaCodec_delete(c);
            }
        return false;
    }

    /// 1 行のバイト数などは端末ごとに違うので、変換器に聞く
    void readLayout() {
        layout_ = true;
        stride_ = o_.width;
        slice_ = o_.height;
        AMediaFormat *f = AMediaCodec_getInputFormat(codecPtr_);
        if (!f) return;
        int32_t v = 0;
        if (AMediaFormat_getInt32(f, AMEDIAFORMAT_KEY_STRIDE, &v) && v >= o_.width) stride_ = v;
        if (AMediaFormat_getInt32(f, "slice-height", &v) && v >= o_.height) slice_ = v;
        if (AMediaFormat_getInt32(f, AMEDIAFORMAT_KEY_COLOR_FORMAT, &v) && (v == kPlanar || v == kSemiPlanar)) color_ = v;
        AMediaFormat_delete(f);
    }

    /// できた分をファイルに書く。end なら最後の印が出るまで待つ
    bool drain(bool end) {
        for (int idle = 0;;) {
            AMediaCodecBufferInfo info;
            const ssize_t i = AMediaCodec_dequeueOutputBuffer(codecPtr_, &info, end ? 10000 : 0);
            if (i == AMEDIACODEC_INFO_TRY_AGAIN_LATER) {
                if (!end) return true;
                if (++idle > 1000) { error_ = "変換器が応答しません"; return false; }
                continue;
            }
            if (i == AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED) {
                AMediaFormat *f = AMediaCodec_getOutputFormat(codecPtr_);
                track_ = AMediaMuxer_addTrack(muxer_, f);
                AMediaFormat_delete(f);
                if (track_ < 0 || !ok(AMediaMuxer_start(muxer_), "AMediaMuxer_start")) return false;
                started_ = true;
                continue;
            }
            if (i < 0) continue;
            size_t cap = 0;
            uint8_t *d = AMediaCodec_getOutputBuffer(codecPtr_, size_t(i), &cap);
            bool good = true;
            // 設定だけの塊は、形式（OUTPUT_FORMAT_CHANGED）に入っているので書かない
            if (d && info.size > 0 && !(info.flags & AMEDIACODEC_BUFFER_FLAG_CODEC_CONFIG) && started_)
                good = ok(AMediaMuxer_writeSampleData(muxer_, size_t(track_), d, &info), "writeSampleData");
            AMediaCodec_releaseOutputBuffer(codecPtr_, size_t(i), false);
            if (!good) return false;
            idle = 0;
            if (info.flags & AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM) return true;
        }
    }

    void close() {
        if (codecPtr_) { AMediaCodec_stop(codecPtr_); AMediaCodec_delete(codecPtr_); codecPtr_ = nullptr; }
        if (muxer_) {
            if (started_) AMediaMuxer_stop(muxer_);
            AMediaMuxer_delete(muxer_);
            muxer_ = nullptr;
            started_ = false;
        }
    }

    Options o_;
    int fd_ = -1;
    AMediaCodec *codecPtr_ = nullptr;
    AMediaMuxer *muxer_ = nullptr;
    ssize_t track_ = -1;
    bool started_ = false, layout_ = false;
    int color_ = kSemiPlanar, stride_ = 0, slice_ = 0;
    long n_ = 0;
    std::vector<uint8_t> uv_;
};

}  // namespace

std::unique_ptr<VideoWriter> openSystemVideoWriter(const VideoWriter::Options &o, QString &error) {
    auto w = std::make_unique<MediaCodecWriter>();
    if (w->start(o)) return w;
    error = w->error();
    return nullptr;
}

#endif
