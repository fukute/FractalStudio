// Windows の動画書き出し（Media Foundation）。ほかの OS では中身が空になる
#include <QtGlobal>
#ifdef Q_OS_WIN

#include "VideoWriter.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <codecapi.h>

#include <QDir>
#include <algorithm>

namespace {

template <class T> class Com {
public:
    Com() = default;
    ~Com() { if (p_) p_->Release(); }
    Com(const Com &) = delete;
    Com &operator=(const Com &) = delete;
    T **out() { if (p_) { p_->Release(); p_ = nullptr; } return &p_; }
    T *operator->() const { return p_; }
    T *get() const { return p_; }
    explicit operator bool() const { return p_ != nullptr; }

private:
    T *p_ = nullptr;
};

class MediaFoundationWriter : public VideoWriter {
public:
    bool start(const Options &o) {
        o_ = o;
        // 「N」版の Windows などには入っていない。あるかどうかを先に確かめる
        if (!LoadLibraryW(L"mfplat.dll") || !LoadLibraryW(L"mfreadwrite.dll")) {
            error_ = "この Windows には動画の部品（Media Foundation）がありません。名前の終わりを .mov にすると書き出せます";
            return false;
        }
        com_ = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
        if (!ok(MFStartup(MF_VERSION, MFSTARTUP_LITE), "MFStartup")) return false;
        mf_ = true;
        if (o.hevc && begin(MFVideoFormat_HEVC)) { codec_ = "H.265"; return true; }
        // H.265 の変換器が無いパソコンもある。そのときは H.264 で書く
        if (begin(MFVideoFormat_H264)) { codec_ = "H.264"; error_.clear(); return true; }
        return false;
    }

    ~MediaFoundationWriter() override {
        writer_.out();             // MFShutdown より先に手放す
        if (mf_) MFShutdown();
        if (com_) CoUninitialize();
    }

    bool add(const uint32_t *px) override {
        const int w = o_.width, h = o_.height;
        const DWORD size = DWORD(w) * h * 3 / 2;
        Com<IMFMediaBuffer> buf;
        Com<IMFSample> sample;
        if (!ok(MFCreateMemoryBuffer(size, buf.out()), "buffer")) return false;
        BYTE *d = nullptr;
        if (!ok(buf->Lock(&d, nullptr, nullptr), "lock")) return false;
        rgbxToNV12(px, w, h, d, w, d + size_t(w) * h, w);
        buf->Unlock();
        buf->SetCurrentLength(size);
        if (!ok(MFCreateSample(sample.out()), "sample") || !ok(sample->AddBuffer(buf.get()), "sample")) return false;
        // 時刻は 100 ナノ秒が単位。コマごとに計算して、端数がたまらないようにする
        const LONGLONG t0 = n_ * 10000000LL / o_.fps, t1 = (n_ + 1) * 10000000LL / o_.fps;
        sample->SetSampleTime(t0);
        sample->SetSampleDuration(t1 - t0);
        n_++;
        return ok(writer_->WriteSample(stream_, sample.get()), "WriteSample");
    }

    bool finish() override { return ok(writer_->Finalize(), "Finalize"); }

private:
    bool ok(HRESULT hr, const char *what) {
        if (SUCCEEDED(hr)) return true;
        error_ = QString("%1 (0x%2)").arg(what).arg(quint32(hr), 8, 16, QChar('0'));
        return false;
    }

    static void common(IMFMediaType *t, const Options &o) {
        t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        t->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
        MFSetAttributeSize(t, MF_MT_FRAME_SIZE, UINT32(o.width), UINT32(o.height));
        MFSetAttributeRatio(t, MF_MT_FRAME_RATE, UINT32(o.fps), 1);
        MFSetAttributeRatio(t, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
        t->SetUINT32(MF_MT_VIDEO_PRIMARIES, MFVideoPrimaries_BT709);
        t->SetUINT32(MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT709);
        t->SetUINT32(MF_MT_TRANSFER_FUNCTION, MFVideoTransFunc_709);
        t->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235);
    }

    bool begin(const GUID &format) {
        const std::wstring path = QDir::toNativeSeparators(o_.path).toStdWString();
        // GPU の変換器を使えるときは使う。だめなパソコンもあるので、付属の変換器でもやり直す
        for (int hw = 1; hw >= 0; hw--) {
            writer_.out();
            Com<IMFAttributes> at;
            Com<IMFMediaType> out, in;
            MFCreateAttributes(at.out(), 2);
            at->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, hw ? TRUE : FALSE);
            at->SetUINT32(MF_SINK_WRITER_DISABLE_THROTTLING, FALSE);
            if (!ok(MFCreateSinkWriterFromURL(path.c_str(), nullptr, at.get(), writer_.out()), "MFCreateSinkWriter")) return false;
            MFCreateMediaType(out.out());
            common(out.get(), o_);
            out->SetGUID(MF_MT_SUBTYPE, format);
            out->SetUINT32(MF_MT_AVG_BITRATE, UINT32(o_.bitRate()));
            if (format == MFVideoFormat_H264) out->SetUINT32(MF_MT_MPEG2_PROFILE, eAVEncH264VProfile_High);
            MFCreateMediaType(in.out());
            common(in.get(), o_);
            in->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
            in->SetUINT32(MF_MT_DEFAULT_STRIDE, UINT32(o_.width));
            in->SetUINT32(MF_MT_ALL_SAMPLES_INDEPENDENT, TRUE);
            if (ok(writer_->AddStream(out.get(), &stream_), "AddStream") &&
                ok(writer_->SetInputMediaType(stream_, in.get(), nullptr), "SetInputMediaType") &&
                ok(writer_->BeginWriting(), "BeginWriting")) return true;
        }
        writer_.out();
        return false;
    }

    Options o_;
    Com<IMFSinkWriter> writer_;
    DWORD stream_ = 0;
    LONGLONG n_ = 0;
    bool com_ = false, mf_ = false;
};

}  // namespace

std::unique_ptr<VideoWriter> openSystemVideoWriter(const VideoWriter::Options &o, QString &error) {
    auto w = std::make_unique<MediaFoundationWriter>();
    if (w->start(o)) return w;
    error = w->error();
    return nullptr;
}

#endif
