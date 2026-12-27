// OpenGL の機能を 1 つずつ小さなシェーダで試し、受け取った値をログに出す。
// 立体の絵がおかしい機種があったときに、どこで食い違うのかを調べるためのもの
#pragma once
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLExtraFunctions>
#include <QString>
#include <vector>

#include "SpaceGL.h"

#ifndef GL_COLOR_ATTACHMENT1
#define GL_COLOR_ATTACHMENT1 0x8CE1
#endif
#ifndef GL_RGBA8
#define GL_RGBA8 0x8058
#endif
#ifndef GL_RGBA32F
#define GL_RGBA32F 0x8814
#endif

namespace glprobe {

/// 画面のスレッドで呼ぶ
inline void run() {
    QSurfaceFormat fmt;
    const bool es = QOpenGLContext::openGLModuleType() == QOpenGLContext::LibGLES || qEnvironmentVariableIsSet("FSX_GLES");
    fmt.setRenderableType(es ? QSurfaceFormat::OpenGLES : QSurfaceFormat::OpenGL);
    fmt.setVersion(3, es ? 0 : 3);
    if (!es) fmt.setProfile(QSurfaceFormat::CoreProfile);
    QOffscreenSurface s;
    s.setFormat(fmt);
    s.create();
    QOpenGLContext c;
    c.setFormat(fmt);
    if (!c.create() || !c.makeCurrent(&s)) { qWarning("SELFTEST probe no context"); return; }
    auto *f = c.extraFunctions();
    GLuint vao, fbo, tex[3];
    f->glGenVertexArrays(1, &vao);
    f->glBindVertexArray(vao);
    f->glGenFramebuffers(1, &fbo);
    f->glGenTextures(3, tex);
    for (int i = 0; i < 3; i++) {
        f->glBindTexture(GL_TEXTURE_2D, tex[i]);
        f->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        f->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        if (i < 2) f->glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 16, 16, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    }
    const std::vector<float> data = {0.1f, 0.2f, 0.3f, 1, 0.4f, 0.5f, 0.6f, 1};
    f->glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32F, 2, 1, 0, GL_RGBA, GL_FLOAT, data.data());
    f->glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    f->glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex[0], 0);
    f->glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, tex[1], 0);
    const GLenum bufs[2] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
    f->glDrawBuffers(2, bufs);
    qWarning("SELFTEST probe fbo %x error %x", unsigned(f->glCheckFramebufferStatus(GL_FRAMEBUFFER)), unsigned(f->glGetError()));

    const char *head = "precision highp float; precision highp int; precision highp sampler2D;\n"
                       "uniform vec4 uOne; uniform vec4 uMany[3]; uniform ivec4 uInts; uniform sampler2D uTex;\n"
                       "layout(location = 0) out vec4 a; layout(location = 1) out vec4 b;\n";
    const char *vs = "void main() { vec2 p = vec2(float((gl_VertexID & 1) << 2) - 1.0, float((gl_VertexID & 2) << 1) - 1.0); gl_Position = vec4(p, 0.0, 1.0); }\n";
    fsx::Settings3D st;
    st.type = fsx::SpaceType::QuaternionJulia;
    st.maxIter = 12;
    const fsx::SpaceParams sp = fsx::makeSpaceParams(st, fsx::spaceDefaultCamera(st.type), 16, 16, 1);
    // 名前が @ で始まるものは、本物のシェーダに main だけを差し替えて付ける
    const struct { const char *name, *body, *want; } tests[] = {
        {"定数", "void main() { a = vec4(0.2, 0.4, 0.6, 1.0); b = vec4(0.8, 0.6, 0.4, 0.2); }", "336699ff cc996633"},
        {"vec4", "void main() { a = uOne; b = uOne; }", "1a334d66 1a334d66"},
        {"配列", "void main() { a = uMany[0]; b = uMany[2]; }", "0d0d0d0d 26262626"},
        {"ivec4", "void main() { a = vec4(uInts) / 255.0; b = vec4(float(uInts.x)) / 255.0; }", "01020304 01010101"},
        {"ビット", "void main() { uint u = floatBitsToUint(-1.0); b = vec4(float(u & 255u), float((u >> 8) & 255u), float((u >> 16) & 255u), float(u >> 24)) / 255.0; a = b; }", "000080bf 000080bf"},
        {"表", "void main() { a = texelFetch(uTex, ivec2(0, 0), 0); b = texelFetch(uTex, ivec2(1, 0), 0); }", "1a334dff 668099ff"},
        {"位置", "void main() { a = vec4(gl_FragCoord.xy, 0.0, 255.0) / 255.0; b = a; }", "(0.5 → 00 か 01)"},
        {"f 付きの数", "float g(float x, out float t) { t = x * 0.5f; return x + 0.25f; } void main() { float t; float r = g(0.5f, t); a = vec4(r, t, pow(0.25f, 0.5f), 1.0f); b = a; }", "bf4080ff bf4080ff"},
        {"@定数", "void main() { oColor = vec4(0.2, 0.4, 0.6, 1.0); oDepth = oColor; }", ""},
        {"@前向き", "void main() { oColor = vec4(uCamFwd.xyz * 0.5 + 0.5, 1.0); oDepth = vec4(vec3(uSize.xyz) / 255.0, 1.0); }", ""},
        {"@光線", "void main() { vec3 rd = normalize(uCamFwd.xyz + uCamRight.xyz * 0.1 + uCamUp.xyz * 0.1); oColor = vec4(rd * 0.5 + 0.5, 1.0); oDepth = vec4(backgroundColor(rd), 1.0); }", ""},
        {"@配色", "void main() { oColor = vec4(gradAt(10), 1.0); oDepth = vec4(gradSample(0.3), 1.0); }", ""},
        {"@距離", "void main() { float t; float d = mapDE(vec3(0.0, 0.0, 1.8), t); oColor = vec4(d, t * 0.1, 0.0, 1.0); oDepth = vec4(calcNormal(vec3(0.0, 0.0, 1.8), 0.001) * 0.5 + 0.5, 1.0); }", ""},
        {"@1 本", "void main() { float d; vec3 c = shadeRay(uCamPos.xyz, uCamFwd.xyz, d); oColor = vec4(c, 1.0); oDepth = vec4(d * 0.1, 0.0, 0.0, 1.0); }", ""},
        {"@1 画素", "void main() { float d; vec3 c = shadePixel(8, 8, d); oColor = vec4(c, 1.0); oDepth = vec4(d * 0.1, 0.0, 0.0, 1.0); }", ""},
    };
    for (const auto &t : tests) {
        const QByteArray ver = es ? "#version 300 es\n" : "#version 330\n";
        const bool real = t.name[0] == '@';
        const QByteArray src[2] = {ver + vs, real ? SpaceGL::fragmentSource(ver, t.body) : ver + head + t.body};
        GLuint p = f->glCreateProgram();
        QByteArray log;
        for (int i = 0; i < 2; i++) {
            GLuint o = f->glCreateShader(i ? GL_FRAGMENT_SHADER : GL_VERTEX_SHADER);
            const char *d = src[i].constData();
            f->glShaderSource(o, 1, &d, nullptr);
            f->glCompileShader(o);
            char buf[500] = {0};
            f->glGetShaderInfoLog(o, 499, nullptr, buf);
            log += buf;
            f->glAttachShader(p, o);
        }
        f->glLinkProgram(p);
        GLint ok = 0;
        f->glGetProgramiv(p, GL_LINK_STATUS, &ok);
        f->glUseProgram(p);
        const float one[4] = {0.1f, 0.2f, 0.3f, 0.4f};
        const float many[12] = {0.05f, 0.05f, 0.05f, 0.05f, 0.1f, 0.1f, 0.1f, 0.1f, 0.15f, 0.15f, 0.15f, 0.15f};
        const GLint ints[4] = {1, 2, 3, 4};
        f->glUniform4fv(f->glGetUniformLocation(p, "uOne"), 1, one);
        f->glUniform4fv(f->glGetUniformLocation(p, "uMany"), 3, many);
        f->glUniform4iv(f->glGetUniformLocation(p, "uInts"), 1, ints);
        f->glUniform1i(f->glGetUniformLocation(p, "uTex"), 0);
        if (real) {
            const char *names[11] = {"uCamPos", "uCamFwd", "uCamRight", "uCamUp", "uJulia", "uLight", "uBgTop", "uBgBottom", "uMisc", "uMisc2", "uMisc3"};
            for (int i = 0; i < 11; i++) f->glUniform4fv(f->glGetUniformLocation(p, names[i]), 1, sp.camPos + 4 * i);
            f->glUniform4iv(f->glGetUniformLocation(p, "uInt"), 1, sp.ints);
            f->glUniform4iv(f->glGetUniformLocation(p, "uSize"), 1, sp.size);
            f->glUniform1i(f->glGetUniformLocation(p, "uGrad"), 0);
        }
        f->glActiveTexture(GL_TEXTURE0);
        f->glBindTexture(GL_TEXTURE_2D, tex[2]);
        f->glViewport(0, 0, 16, 16);
        f->glDrawArrays(GL_TRIANGLES, 0, 3);
        unsigned char px[2][16 * 16 * 4] = {};
        for (int i = 0; i < 2; i++) {
            f->glReadBuffer(bufs[i]);
            f->glReadPixels(0, 0, 16, 16, GL_RGBA, GL_UNSIGNED_BYTE, px[i]);
        }
        QString got;
        for (auto &q : px) got += QString("%1%2%3%4 ").arg(q[0], 2, 16, QChar('0')).arg(q[1], 2, 16, QChar('0')).arg(q[2], 2, 16, QChar('0')).arg(q[3], 2, 16, QChar('0'));
        qWarning("SELFTEST probe %s link %d error %x  got %s want %s %s", t.name, int(ok), unsigned(f->glGetError()), qUtf8Printable(got), t.want, log.constData());
        f->glDeleteProgram(p);
    }
    f->glDeleteTextures(3, tex);
    f->glDeleteFramebuffers(1, &fbo);
    c.doneCurrent();
}

}  // namespace glprobe
