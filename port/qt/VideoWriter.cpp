#include "VideoWriter.h"

#include <QBuffer>
#include <QDataStream>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QProcess>
#include <QStandardPaths>
#include <algorithm>
#include <cmath>
#include <vector>

#include "fsx_render.h"

double VideoWriter::Options::bitRate() const {
    const double bits = double(width) * height * std::max(1, fps) * 0.25 * std::max(0.2, quality);
    return std::min(400e6, std::max(4e6, bits));
}

void rgbxToNV12(const uint32_t *src, int w, int h, uint8_t *y, int yStride, uint8_t *uv, int uvStride) {
    // BT.709。係数は 16 ビットの固定小数
    fsx::parallelFor((h + 1) / 2, [&](int j) {
        for (int k = 0; k < 2; k++) {
            const int row = std::min(h - 1, 2 * j + k);
            const uint32_t *s = src + size_t(row) * w;
            uint8_t *d = y + size_t(row) * yStride;
            for (int x = 0; x < w; x++) {
                const int r = s[x] & 0xFF, g = (s[x] >> 8) & 0xFF, b = (s[x] >> 16) & 0xFF;
                d[x] = uint8_t((11966 * r + 40254 * g + 4064 * b + (16 << 16) + 32768) >> 16);
            }
        }
        const uint32_t *a = src + size_t(2 * j) * w, *b = src + size_t(std::min(h - 1, 2 * j + 1)) * w;
        uint8_t *d = uv + size_t(j) * uvStride;
        for (int x = 0; x + 1 < w; x += 2) {
            int r = 0, g = 0, bl = 0;
            for (uint32_t p : {a[x], a[x + 1], b[x], b[x + 1]}) { r += p & 0xFF; g += (p >> 8) & 0xFF; bl += (p >> 16) & 0xFF; }
            d[x] = uint8_t((-6596 * r - 22189 * g + 28784 * bl + (128 << 18) + 131072) >> 18);
            d[x + 1] = uint8_t((28784 * r - 26145 * g - 2639 * bl + (128 << 18) + 131072) >> 18);
        }
    });
}

namespace {

// ======================================================================
//  ffmpeg コマンド（Linux）
// ======================================================================
QString ffmpegPath() {
    static const QString p = QStandardPaths::findExecutable("ffmpeg");
    return p;
}

class FfmpegWriter : public VideoWriter {
public:
    bool start(const Options &o) {
        o_ = o;
        // ffmpeg の作り方によって入っている変換器が違うので、使えるものを順に探す
        QProcess q;
        q.start(ffmpegPath(), {"-hide_banner", "-v", "error", "-encoders"});
        if (!q.waitForFinished(10000)) { error_ = "ffmpeg が応答しません"; return false; }
        const QString have = QString::fromUtf8(q.readAllStandardOutput());
        QStringList order = o.hevc ? QStringList{"libx265"} : QStringList{};
        order << "libx264" << "libopenh264" << "mpeg4";
        QString enc;
        for (const QString &e : order)
            if (enc.isEmpty() && have.contains(" " + e + " ")) enc = e;
        if (enc.isEmpty()) { error_ = "ffmpeg に使える変換器がありません"; return false; }
        codec_ = enc == "libx265" ? "H.265" : enc == "mpeg4" ? "MPEG-4" : "H.264";

        QStringList a{"-hide_banner", "-v", "error", "-y",
                      "-f", "rawvideo", "-pix_fmt", "rgb0", "-s", QString("%1x%2").arg(o.width).arg(o.height),
                      "-r", QString::number(o.fps), "-i", "-",
                      "-vf", "scale=out_color_matrix=bt709:out_range=tv,format=yuv420p",
                      "-c:v", enc, "-b:v", QString::number(qint64(o.bitRate())), "-g", QString::number(o.fps * 2),
                      "-colorspace", "bt709", "-color_primaries", "bt709", "-color_trc", "bt709", "-color_range", "tv",
                      "-movflags", "+faststart"};
        if (enc == "libx265") a << "-tag:v" << "hvc1" << "-x265-params" << "log-level=error";
        a << o.path;
        p_.setProcessChannelMode(QProcess::MergedChannels);
        p_.start(ffmpegPath(), a);
        if (!p_.waitForStarted(10000)) { error_ = "ffmpeg を始められません"; return false; }
        return true;
    }
    bool add(const uint32_t *px) override {
        const char *d = reinterpret_cast<const char *>(px);
        qint64 left = qint64(o_.width) * o_.height * 4;
        while (left > 0) {
            const qint64 n = p_.write(d, left);
            if (n < 0) return fail();
            d += n;
            left -= n;
            // ためすぎるとメモリを使い切るので、渡し終わるまで待つ
            while (p_.bytesToWrite() > 0)
                if (!p_.waitForBytesWritten(60000)) return fail();
        }
        return true;
    }
    bool finish() override {
        p_.closeWriteChannel();
        if (!p_.waitForFinished(-1)) return fail();
        if (p_.exitStatus() != QProcess::NormalExit || p_.exitCode() != 0) return fail();
        return true;
    }
    ~FfmpegWriter() override {
        if (p_.state() == QProcess::NotRunning) return;
        p_.closeWriteChannel();
        if (!p_.waitForFinished(5000)) { p_.kill(); p_.waitForFinished(2000); }
    }

private:
    bool fail() {
        error_ = QString::fromUtf8(p_.readAll()).trimmed().left(300);
        if (error_.isEmpty()) error_ = "ffmpeg が途中で止まりました";
        return false;
    }
    QProcess p_;
    Options o_;
};

// ======================================================================
//  Motion JPEG の MOV。JPEG を並べて、最後に目次（moov）を書くだけの単純な形
// ======================================================================
class MjpegWriter : public VideoWriter {
public:
    bool start(const Options &o) {
        o_ = o;
        codec_ = "Motion JPEG";
        f_.setFileName(o.path);
        if (!f_.open(QIODevice::WriteOnly)) { error_ = f_.errorString(); return false; }
        QByteArray h;
        QDataStream s(&h, QIODevice::WriteOnly);
        s << quint32(20);
        s.writeRawData("ftypqt  ", 8);
        s << quint32(0x200);
        s.writeRawData("qt  ", 4);
        // 4GB を超えてもよいように、長さは 64 ビットで書く（あとで正しい値に直す）
        s << quint32(1);
        s.writeRawData("mdat", 4);
        s << quint64(0);
        mdat_ = 20;
        return put(h);
    }
    bool add(const uint32_t *px) override {
        QImage img(reinterpret_cast<const uchar *>(px), o_.width, o_.height, o_.width * 4, QImage::Format_RGBX8888);
        QByteArray jpg;
        QBuffer b(&jpg);
        b.open(QIODevice::WriteOnly);
        const int q = std::min(98, std::max(60, int(88 + 5 * std::log2(std::max(0.1, o_.quality)))));
        if (!img.convertToFormat(QImage::Format_RGB888).save(&b, "JPG", q)) { error_ = "JPEG にできません"; return false; }
        offsets_.push_back(quint64(f_.pos()));
        sizes_.push_back(quint32(jpg.size()));
        return put(jpg);
    }
    bool finish() override {
        const quint64 end = quint64(f_.pos());
        const quint32 n = quint32(sizes_.size()), fps = quint32(o_.fps);
        if (!put(box("moov", mvhd(n, fps) + box("trak", tkhd(n) + box("mdia", mdhd(n, fps) + hdlr("mhlr", "vide") +
                 box("minf", vmhd() + hdlr("dhlr", "alis") + dinf() + box("stbl", stsd() + stts(n) + stsc() + stsz() + co64()))))))) return false;
        QByteArray len;
        QDataStream(&len, QIODevice::WriteOnly) << quint64(end - mdat_);
        if (!f_.seek(qint64(mdat_) + 8) || !put(len)) return false;
        f_.close();
        return true;
    }

private:
    bool put(const QByteArray &b) {
        if (f_.write(b) == b.size()) return true;
        error_ = f_.errorString();
        return false;
    }
    static QByteArray box(const char *name, const QByteArray &body) {
        QByteArray o;
        QDataStream s(&o, QIODevice::WriteOnly);
        s << quint32(body.size() + 8);
        s.writeRawData(name, 4);
        return o + body;
    }
    template <class F> static QByteArray make(const char *name, F fill) {
        QByteArray b;
        QDataStream s(&b, QIODevice::WriteOnly);
        fill(s);
        return box(name, b);
    }
    static void matrix(QDataStream &s) {
        for (quint32 v : {0x10000u, 0u, 0u, 0u, 0x10000u, 0u, 0u, 0u, 0x40000000u}) s << v;
    }
    static QByteArray mvhd(quint32 n, quint32 fps) {
        return make("mvhd", [&](QDataStream &s) {
            s << quint32(0) << quint32(0) << quint32(0) << fps << n << quint32(0x10000) << quint16(0x100);
            for (int i = 0; i < 10; i++) s << quint8(0);
            matrix(s);
            for (int i = 0; i < 6; i++) s << quint32(0);
            s << quint32(2);
        });
    }
    QByteArray tkhd(quint32 n) const {
        return make("tkhd", [&](QDataStream &s) {
            s << quint32(7) << quint32(0) << quint32(0) << quint32(1) << quint32(0) << n << quint32(0) << quint32(0)
              << quint16(0) << quint16(0) << quint16(0) << quint16(0);
            matrix(s);
            s << quint32(quint32(o_.width) << 16) << quint32(quint32(o_.height) << 16);
        });
    }
    static QByteArray mdhd(quint32 n, quint32 fps) {
        return make("mdhd", [&](QDataStream &s) { s << quint32(0) << quint32(0) << quint32(0) << fps << n << quint16(0) << quint16(0); });
    }
    static QByteArray hdlr(const char *type, const char *sub) {
        return make("hdlr", [&](QDataStream &s) {
            s << quint32(0);
            s.writeRawData(type, 4);
            s.writeRawData(sub, 4);
            s << quint32(0) << quint32(0) << quint32(0) << quint8(0);
        });
    }
    static QByteArray vmhd() {
        return make("vmhd", [](QDataStream &s) { s << quint32(1) << quint16(0x40) << quint16(0x8000) << quint16(0x8000) << quint16(0x8000); });
    }
    static QByteArray dinf() {
        return box("dinf", make("dref", [](QDataStream &s) {
            s << quint32(0) << quint32(1) << quint32(12);
            s.writeRawData("alis", 4);
            s << quint32(1);
        }));
    }
    QByteArray stsd() const {
        return make("stsd", [&](QDataStream &s) {
            s << quint32(0) << quint32(1) << quint32(86);
            s.writeRawData("jpeg", 4);
            s << quint32(0) << quint16(0) << quint16(1) << quint16(0) << quint16(0);
            s.writeRawData("FSX ", 4);
            s << quint32(0x200) << quint32(0x300) << quint16(o_.width) << quint16(o_.height)
              << quint32(0x480000) << quint32(0x480000) << quint32(0) << quint16(1);
            char name[32] = {0};
            name[0] = 12;
            std::copy_n("Photo - JPEG", 12, name + 1);
            s.writeRawData(name, 32);
            s << quint16(24) << quint16(0xFFFF);
        });
    }
    static QByteArray stts(quint32 n) {
        return make("stts", [&](QDataStream &s) { s << quint32(0) << quint32(1) << n << quint32(1); });
    }
    static QByteArray stsc() {
        return make("stsc", [](QDataStream &s) { s << quint32(0) << quint32(1) << quint32(1) << quint32(1) << quint32(1); });
    }
    QByteArray stsz() const {
        return make("stsz", [&](QDataStream &s) {
            s << quint32(0) << quint32(0) << quint32(sizes_.size());
            for (quint32 v : sizes_) s << v;
        });
    }
    QByteArray co64() const {
        return make("co64", [&](QDataStream &s) {
            s << quint32(0) << quint32(offsets_.size());
            for (quint64 v : offsets_) s << v;
        });
    }

    Options o_;
    QFile f_;
    quint64 mdat_ = 0;
    std::vector<quint64> offsets_;
    std::vector<quint32> sizes_;
};

}  // namespace

QString VideoWriter::extension() {
#if defined(Q_OS_WIN) || defined(Q_OS_ANDROID)
    return "mp4";
#else
    return ffmpegPath().isEmpty() ? "mov" : "mp4";
#endif
}

std::unique_ptr<VideoWriter> VideoWriter::open(const Options &o, QString &error) {
    if (o.path.endsWith(".mov", Qt::CaseInsensitive)) {
        auto w = std::make_unique<MjpegWriter>();
        if (w->start(o)) return w;
        error = w->error();
        return nullptr;
    }
#if defined(Q_OS_WIN) || defined(Q_OS_ANDROID)
    return openSystemVideoWriter(o, error);
#else
    if (ffmpegPath().isEmpty()) {
        error = "MP4 にするには ffmpeg が要ります。無いときは、名前の終わりを .mov にしてください";
        return nullptr;
    }
    auto w = std::make_unique<FfmpegWriter>();
    if (w->start(o)) return w;
    error = w->error();
    return nullptr;
#endif
}
