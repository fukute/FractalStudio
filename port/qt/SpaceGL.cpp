#include "SpaceGL.h"

#include <QElapsedTimer>
#include <QFile>
#include <QMutexLocker>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLExtraFunctions>
#include <QRegularExpression>
#include <algorithm>
#include <cstring>

#ifndef GL_RGBA32F
#define GL_RGBA32F 0x8814
#endif
#ifndef GL_COLOR_ATTACHMENT1
#define GL_COLOR_ATTACHMENT1 0x8CE1     // Android の見出しは OpenGL ES 2.0 の分しか無い
#endif
#ifndef GL_RGBA8
#define GL_RGBA8 0x8058
#endif

// ---------------------------------------------------------------- シェーダ
static const char *kVertex = R"(
void main() {
    // 画面をちょうど覆う大きな三角形 1 つ
    vec2 p = vec2(float((gl_VertexID & 1) << 2) - 1.0, float((gl_VertexID & 2) << 1) - 1.0);
    gl_Position = vec4(p, 0.0, 1.0);
}
)";

static const char *kHeader = R"(
precision highp float;
precision highp int;
precision highp sampler2D;
#define OUT(T) out T
#define ATAN2(y, x) atan(y, x)
uniform vec4 uCamPos, uCamFwd, uCamRight, uCamUp, uJulia, uLight, uBgTop, uBgBottom, uMisc, uMisc2, uMisc3;
uniform ivec4 uInt, uSize;
uniform ivec2 uOrigin;
uniform sampler2D uGrad;
layout(location = 0) out vec4 oColor;
layout(location = 1) out vec4 oDepth;
vec3 gradAt(int i) { return texelFetch(uGrad, ivec2(i, 0), 0).xyz; }
)";

static const char *kMain = R"(
void main() {
    float d;
    vec3 c = shadePixel(int(gl_FragCoord.x) + uOrigin.x, int(gl_FragCoord.y) + uOrigin.y, d);
    oColor = vec4(c, 1.0);
    // 距離は小数のまま受け取りたいが、小数の描画先が無い機種があるので、4 つの整数に分けて渡す
    uint b = floatBitsToUint(d);
    oDepth = vec4(float(b & 255u), float((b >> 8) & 255u), float((b >> 16) & 255u), float(b >> 24)) / 255.0;
}
)";

/// vec4 の変数の名前。SpaceParams の並びと同じ順
static const char *const kVec4[] = {"uCamPos", "uCamFwd", "uCamRight", "uCamUp", "uJulia", "uLight",
                                    "uBgTop", "uBgBottom", "uMisc", "uMisc2", "uMisc3"};

struct SpaceGL::Impl {
    QOpenGLContext ctx;
    QOpenGLExtraFunctions *f = nullptr;
    GLuint program = 0, vao = 0, fbo = 0, color = 0, depth = 0, grad = 0;
    GLint loc[11] = {}, locInt = -1, locSize = -1, locOrigin = -1, locGrad = -1;
    int tileW = 0, tileH = 0;
    std::vector<float> gradNow;
    bool mobile = false;

    QString build(const char *version);
    QString start(QOffscreenSurface *s, QString &device, bool force);
    bool draw(const fsx::SpaceParams &p, const std::vector<float> &grad, fsx::CancelToken *token, fsx::SpaceImage &out);
    QString check();
    void stop(QOffscreenSurface *s);
};

static GLuint compile(QOpenGLExtraFunctions *f, GLenum type, const QByteArray &src, QString &err) {
    GLuint s = f->glCreateShader(type);
    const char *p = src.constData();
    f->glShaderSource(s, 1, &p, nullptr);
    f->glCompileShader(s);
    GLint ok = 0;
    f->glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2000] = {0};
        f->glGetShaderInfoLog(s, sizeof log, nullptr, log);
        err = QString::fromUtf8(log).trimmed();
        f->glDeleteShader(s);
        return 0;
    }
    return s;
}

/// 日本語のコメントを受け付けないドライバがあるので、コメントを落として渡す
static QByteArray strip(const QByteArray &src) {
    QByteArray o;
    for (const QByteArray &line : src.split('\n')) {
        const int c = int(line.indexOf("//"));
        o += (c >= 0 ? line.left(c) : line) + '\n';
    }
    return o;
}

QByteArray SpaceGL::fragmentSource(const QByteArray &version, const QByteArray &mainBody) {
    QFile file(":/space3d.glsl");
    if (!file.open(QIODevice::ReadOnly)) return QByteArray();
    QString s = QString::fromUtf8(strip(QByteArray(kHeader) + file.readAll() + (mainBody.isEmpty() ? QByteArray(kMain) : mainBody)));
    // 0.5f のような f 付きの数は、OpenGL ES 3.0 の決まりでは正しいが、読み違える処理系がある
    // （Android のエミュレータで確認）。C++ と違って f が無くても同じ意味なので、取ってから渡す
    static const QRegularExpression suffix("(\\b\\d+(?:\\.\\d*)?(?:e[+-]?\\d+)?)f\\b");
    s.replace(suffix, "\\1");
    return version + s.toUtf8();
}

QString SpaceGL::Impl::build(const char *version) {
    QString err;
    GLuint v = compile(f, GL_VERTEX_SHADER, version + strip(kVertex), err);
    if (!v) return err;
    GLuint s = compile(f, GL_FRAGMENT_SHADER, SpaceGL::fragmentSource(version), err);
    if (!s) { f->glDeleteShader(v); return err; }
    program = f->glCreateProgram();
    f->glAttachShader(program, v);
    f->glAttachShader(program, s);
    f->glLinkProgram(program);
    f->glDeleteShader(v);
    f->glDeleteShader(s);
    GLint ok = 0;
    f->glGetProgramiv(program, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2000] = {0};
        f->glGetProgramInfoLog(program, sizeof log, nullptr, log);
        return "link: " + QString::fromUtf8(log).trimmed();
    }
    return QString();
}

QString SpaceGL::Impl::start(QOffscreenSurface *surface, QString &device, bool force) {
    ctx.setFormat(surface->requestedFormat());
    if (!ctx.create()) return "OpenGL を始められませんでした";
    if (!ctx.makeCurrent(surface)) return "OpenGL を始められませんでした";
    f = ctx.extraFunctions();
    const QSurfaceFormat fmt = ctx.format();
    const char *name = reinterpret_cast<const char *>(f->glGetString(GL_RENDERER));
    device = QString("%1（OpenGL%2 %3.%4）").arg(QString::fromUtf8(name ? name : "?"), ctx.isOpenGLES() ? " ES" : "")
                 .arg(fmt.majorVersion()).arg(fmt.minorVersion());
    mobile = ctx.isOpenGLES();
    const auto have = qMakePair(fmt.majorVersion(), fmt.minorVersion());
    if (have < (ctx.isOpenGLES() ? qMakePair(3, 0) : qMakePair(3, 3))) return "OpenGL の版が古い";

    // GPU の無い環境で代わりに CPU が OpenGL のふりをしているもの。それなら自前の CPU 版のほうが速い
    for (const char *soft : {"swiftshader", "llvmpipe", "softpipe", "gdi generic", "basic render"})
        if (!force && device.contains(QLatin1String(soft), Qt::CaseInsensitive)) return "GPU が見つかりません";

    QString err = build(ctx.isOpenGLES() ? "#version 300 es\n" : "#version 330\n");
    if (!err.isEmpty()) return err;
    for (int i = 0; i < 11; i++) loc[i] = f->glGetUniformLocation(program, kVec4[i]);
    locInt = f->glGetUniformLocation(program, "uInt");
    locSize = f->glGetUniformLocation(program, "uSize");
    locOrigin = f->glGetUniformLocation(program, "uOrigin");
    locGrad = f->glGetUniformLocation(program, "uGrad");

    f->glGenVertexArrays(1, &vao);
    f->glGenFramebuffers(1, &fbo);
    auto texture = [&](GLuint &t) {
        f->glGenTextures(1, &t);
        f->glBindTexture(GL_TEXTURE_2D, t);
        f->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        f->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        f->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        f->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    };
    // 絵は区画に分けて描いて、できた分から受け取る。大きな絵でも GPU のメモリは増えない
    tileW = 1024;
    tileH = 256;
    texture(color);
    f->glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, tileW, tileH, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    texture(depth);
    f->glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, tileW, tileH, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    texture(grad);
    f->glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    f->glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, color, 0);
    f->glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, depth, 0);
    const GLenum bufs[2] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
    f->glDrawBuffers(2, bufs);
    if (f->glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) return "描画先を作れませんでした";
    f->glPixelStorei(GL_PACK_ALIGNMENT, 4);
    while (f->glGetError() != GL_NO_ERROR) {}
    return check();
}

/// 小さな絵を GPU と CPU の両方で描いて比べる。エラーを出さずに違う絵を描く機種があっても、
/// ここで気付いて CPU に切り替えられるように、始めに 1 回だけ確かめる
QString SpaceGL::Impl::check() {
    fsx::Settings3D s;
    s.type = fsx::SpaceType::QuaternionJulia;
    s.maxIter = fsx::spaceDefaultIter(s.type);
    const fsx::SpaceParams p = fsx::makeSpaceParams(s, fsx::spaceDefaultCamera(s.type), 40, 30, 1);
    const std::vector<float> grad = fsx::spaceGradient(fsx::GradientPalette::presets()[0]);
    fsx::SpaceImage a, b;
    if (!draw(p, grad, nullptr, a) || !fsx::renderSpaceCPU(p, grad, nullptr, b)) return "GPU の描いた絵を受け取れませんでした";
    double sum = 0;
    int off = 0;
    for (size_t i = 0; i < a.px.size(); i++) {
        for (int c = 0; c < 24; c += 8) sum += std::abs(int((a.px[i] >> c) & 255) - int((b.px[i] >> c) & 255));
        off += (a.depth[i] > 0) != (b.depth[i] > 0);
    }
    const double diff = sum / 3 / double(a.px.size());
    if (diff < 12 && off < int(a.px.size()) / 20) return QString();
    qWarning("GPU check: color %.1f/255, depth %d/%d, first pixel %08x (CPU %08x) depth %g (CPU %g)", diff, off, int(a.px.size()),
             a.px[0], b.px[0], double(a.depth[0]), double(b.depth[0]));
    return "GPU の描いた絵が正しくありません";
}

void SpaceGL::Impl::stop(QOffscreenSurface *s) {
    if (!f || !ctx.makeCurrent(s)) return;
    if (program) f->glDeleteProgram(program);
    if (vao) f->glDeleteVertexArrays(1, &vao);
    if (fbo) f->glDeleteFramebuffers(1, &fbo);
    for (GLuint *t : {&color, &depth, &grad}) if (*t) f->glDeleteTextures(1, t);
    ctx.doneCurrent();
}

// ---------------------------------------------------------------- 外との境目
SpaceGL &SpaceGL::shared() {
    static SpaceGL g;
    return g;
}

SpaceGL::~SpaceGL() { shutdown(); }

void SpaceGL::prepare() {
    if (host_) return;
    QSurfaceFormat fmt;
    // FSX_GLES=1 で、Linux のパソコンでも Android と同じ OpenGL ES で確かめられる
    if (QOpenGLContext::openGLModuleType() == QOpenGLContext::LibGLES || qEnvironmentVariableIsSet("FSX_GLES")) {
        fmt.setRenderableType(QSurfaceFormat::OpenGLES);
        fmt.setVersion(3, 0);
    } else {
        fmt.setRenderableType(QSurfaceFormat::OpenGL);
        fmt.setVersion(3, 3);
        fmt.setProfile(QSurfaceFormat::CoreProfile);
    }
    surface_ = new QOffscreenSurface;
    surface_->setFormat(fmt);
    surface_->create();
    host_ = new QObject;
    host_->moveToThread(&thread_);
    thread_.setObjectName("SpaceGL");
    thread_.start();
}

void SpaceGL::shutdown() {
    if (!host_) return;
    QMetaObject::invokeMethod(host_, [this] {
        if (gl_) gl_->stop(surface_);
        gl_.reset();
    }, Qt::BlockingQueuedConnection);
    thread_.quit();
    thread_.wait();
    delete host_;
    host_ = nullptr;
    delete surface_;
    surface_ = nullptr;
}

QString SpaceGL::deviceName() const { QMutexLocker l(&info_); return device_; }
QString SpaceGL::failure() const { QMutexLocker l(&info_); return failure_; }

bool SpaceGL::render(const fsx::SpaceParams &p, const std::vector<float> &grad, fsx::CancelToken *token, fsx::SpaceImage &out) {
    QMutexLocker one(&busy_);
    if (token && token->cancelled()) return false;
    if (enabled_ && !broken_ && host_ && surface_ && surface_->isValid()) {
        bool ok = false;
        QMetaObject::invokeMethod(host_, [&] { ok = renderGL(p, grad, token, out); }, Qt::BlockingQueuedConnection);
        if (ok) { usedGPU_ = true; return true; }
        if (token && token->cancelled()) return false;
        // ここに来るのは GPU が使えなかったとき。以後は CPU で描く
        broken_ = true;
    }
    usedGPU_ = false;
    return fsx::renderSpaceCPU(p, grad, token, out);
}

bool SpaceGL::renderGL(const fsx::SpaceParams &p, const std::vector<float> &grad, fsx::CancelToken *token, fsx::SpaceImage &out) {
    if (!gl_) {
        gl_ = std::make_unique<Impl>();
        QString device;
        const QString err = gl_->start(surface_, device, force_);
        QMutexLocker l(&info_);
        device_ = device;
        failure_ = err;
        if (!err.isEmpty()) {
            qWarning("GPU で描けません: %s / %s", qPrintable(device), qPrintable(err));
            return false;
        }
    }
    if (!gl_->ctx.makeCurrent(surface_)) return false;
    if (gl_->draw(p, grad, token, out)) return true;
    if (!(token && token->cancelled())) {
        QMutexLocker l(&info_);
        failure_ = "GPU の描いた絵を受け取れませんでした";
    }
    return false;
}

bool SpaceGL::Impl::draw(const fsx::SpaceParams &p, const std::vector<float> &colors, fsx::CancelToken *token, fsx::SpaceImage &out) {
    const int w = p.size[0], h = p.size[1];
    out.width = w;
    out.height = h;
    out.px.assign(size_t(w) * h, 0xFF000000u);
    out.depth.assign(size_t(w) * h, -1.f);

    f->glDisable(GL_BLEND);
    f->glDisable(GL_DEPTH_TEST);
    f->glDisable(GL_DITHER);
    f->glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    f->glBindVertexArray(vao);
    f->glUseProgram(program);
    f->glActiveTexture(GL_TEXTURE0);
    f->glBindTexture(GL_TEXTURE_2D, grad);
    if (gradNow != colors) {
        f->glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32F, 256, 1, 0, GL_RGBA, GL_FLOAT, colors.data());
        gradNow = colors;
    }
    f->glUniform1i(locGrad, 0);
    const float *const v[11] = {p.camPos, p.camFwd, p.camRight, p.camUp, p.julia, p.light, p.bgTop, p.bgBottom, p.misc, p.misc2, p.misc3};
    for (int i = 0; i < 11; i++) f->glUniform4fv(loc[i], 1, v[i]);
    f->glUniform4iv(locInt, 1, p.ints);
    f->glUniform4iv(locSize, 1, p.size);

    // 1 回の注文が長いと、画面全体の動きが止まり、OS に打ち切られることもある（Windows は 2 秒）。
    // 少ない行数から始めて、1 回が短く収まる範囲で増やしていく
    const double aim = mobile ? 0.020 : 0.040;
    int rows = 8;
    std::vector<uint32_t> tile(size_t(tileW) * tileH);
    for (int y = 0; y < h;) {
        const int n = std::min(rows, std::min(tileH, h - y));
        double worst = 0;
        for (int x = 0; x < w; x += tileW) {
            if (token && token->cancelled()) return false;
            const int m = std::min(tileW, w - x);
            QElapsedTimer t;
            t.start();
            f->glViewport(0, 0, m, n);
            f->glUniform2i(locOrigin, x, y);
            f->glDrawArrays(GL_TRIANGLES, 0, 3);
            // 受け取ると、描き終わるまで待つことにもなる
            f->glReadBuffer(GL_COLOR_ATTACHMENT0);
            f->glReadPixels(0, 0, m, n, GL_RGBA, GL_UNSIGNED_BYTE, tile.data());
            for (int j = 0; j < n; j++)
                std::copy_n(&tile[size_t(j) * m], m, &out.px[size_t(y + j) * w + x]);
            f->glReadBuffer(GL_COLOR_ATTACHMENT1);
            f->glReadPixels(0, 0, m, n, GL_RGBA, GL_UNSIGNED_BYTE, tile.data());
            for (int j = 0; j < n; j++)
                std::memcpy(&out.depth[size_t(y + j) * w + x], &tile[size_t(j) * m], size_t(m) * 4);
            worst = std::max(worst, double(t.nsecsElapsed()) / 1e9);
        }
        y += n;
        const double k = std::min(3.0, std::max(0.25, aim / std::max(1e-5, worst)));
        rows = std::max(1, std::min(tileH, int(n * k)));
    }
    const GLenum e = f->glGetError();
    if (e != GL_NO_ERROR) qWarning("OpenGL error 0x%x", unsigned(e));
    return e == GL_NO_ERROR;
}
