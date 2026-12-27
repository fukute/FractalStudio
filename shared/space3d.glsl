// 立体フラクタルのレイマーチング（macOS 版 Fractal/Shaders.metal に対応）
//
// このファイルは 2 通りに使う。
//   ・GPU：OpenGL 3.3 / OpenGL ES 3.0 のフラグメントシェーダとして（port/qt/SpaceGL.cpp）
//   ・CPU：C++ のソースとして取り込む（shared/fsx_space.cpp）。GPU が使えない環境用
// 両方で通るように、次の決まりで書く。
//   ・小数は 0.5f のように f を付ける
//   ・vec3 の並べ替え（p.xzy など）は使わず、vec3(p.x, p.z, p.y) と書く
//   ・値を返す引数は OUT(float) x、atan(y, x) は ATAN2(y, x)
// 使う側が用意するもの：
//   uCamPos uCamFwd uCamRight uCamUp(w=tan(視野角/2)) uJulia uLight(w=鏡面反射) uBgTop uBgBottom
//   uMisc  = べき指数, 箱のスケール, 高さ, 色の密度
//   uMisc2 = 色のずらし, AO, 影, 霧
//   uMisc3 = 細かさ, 最大距離, 囲む球の半径, カメラの距離
//   uInt   = 種類, 反復回数, 最大ステップ数, （未使用）
//   uSize  = 絵の幅, 高さ, アンチエイリアス, （未使用）
//   vec3 gradAt(int i)  … 256 色のグラデーション（線形）

float mod2(float x) { return x - 2.0f * floor(x * 0.5f); }

// ---------------------------------------------------------------- 距離の見積もり
float deMandelbulb(vec3 pos, float power, int iters, OUT(float) trap) {
    vec3 z = pos;
    float dr = 1.0f;
    float r = length(z);
    trap = 1e10f;
    for (int i = 0; i < iters; i++) {
        r = length(z);
        if (r > 2.0f) break;
        r = max(r, 1e-7f);
        float theta = acos(clamp(z.z / r, -1.0f, 1.0f)) * power;
        float phi = ATAN2(z.y, z.x) * power;
        float zr = pow(r, power - 1.0f);
        dr = zr * power * dr + 1.0f;
        zr *= r;
        float st = sin(theta);
        z = vec3(st * cos(phi), sin(phi) * st, cos(theta)) * zr + pos;
        trap = min(trap, length(z));
    }
    r = max(r, 1e-7f);
    return 0.5f * log(r) * r / dr;
}

float deQJulia(vec3 p, vec4 c, int iters, OUT(float) trap) {
    vec4 z = vec4(p.x, p.y, p.z, 0.0f);
    float md2 = 1.0f;
    float mz2 = dot(z, z);
    trap = 1e10f;
    for (int i = 0; i < iters; i++) {
        md2 *= 4.0f * mz2;
        float v2 = z.y * z.y + z.z * z.z + z.w * z.w;
        float k = 2.0f * z.x;
        z = vec4(z.x * z.x - v2 + c.x, k * z.y + c.y, k * z.z + c.z, k * z.w + c.w);
        mz2 = dot(z, z);
        trap = min(trap, mz2);
        if (mz2 > 4.0f) break;
    }
    mz2 = max(mz2, 1e-12f);
    return 0.25f * sqrt(mz2 / md2) * log(mz2);
}

float deMandelbox(vec3 p, float scale, int iters, OUT(float) trap) {
    vec3 z = p;
    float dr = 1.0f;
    trap = 1e10f;
    for (int i = 0; i < iters; i++) {
        z = clamp(z, vec3(-1.0f), vec3(1.0f)) * 2.0f - z;
        float r2 = dot(z, z);
        if (r2 < 0.25f) {
            z = z * 4.0f;
            dr *= 4.0f;
        } else if (r2 < 1.0f) {
            float k = 1.0f / r2;
            z = z * k;
            dr *= k;
        }
        z = z * scale + p;
        dr = dr * abs(scale) + 1.0f;
        trap = min(trap, r2);
    }
    return length(z) / abs(dr);
}

float sdBox(vec3 p, vec3 b) {
    vec3 d = abs(p) - b;
    return min(max(d.x, max(d.y, d.z)), 0.0f) + length(max(d, vec3(0.0f)));
}

float deMenger(vec3 p, int iters, OUT(float) trap) {
    float d = sdBox(p, vec3(1.0f));
    float s = 1.0f;
    trap = 0.0f;
    for (int m = 0; m < iters; m++) {
        vec3 a = vec3(mod2(p.x * s), mod2(p.y * s), mod2(p.z * s)) - vec3(1.0f);
        s *= 3.0f;
        vec3 r = abs(vec3(1.0f) - abs(a) * 3.0f);
        float da = max(r.x, r.y);
        float db = max(r.y, r.z);
        float dc = max(r.z, r.x);
        float c = (min(da, min(db, dc)) - 1.0f) / s;
        if (c > d) {
            d = c;
            trap = float(m + 1) / float(iters) + 0.15f * length(a);
        }
    }
    return d;
}

float deSierpinski(vec3 p, int iters, OUT(float) trap) {
    vec3 z = p;
    float scale = 1.0f;
    trap = 1e10f;
    for (int n = 0; n < iters; n++) {
        if (z.x + z.y < 0.0f) { float t = z.x; z.x = -z.y; z.y = -t; }
        if (z.x + z.z < 0.0f) { float t = z.x; z.x = -z.z; z.z = -t; }
        if (z.y + z.z < 0.0f) { float t = z.y; z.y = -z.z; z.z = -t; }
        z = z * 2.0f - vec3(1.0f);
        scale *= 0.5f;
        trap = min(trap, dot(z, z));
    }
    return length(z) * scale;
}

float mapDE(vec3 p, OUT(float) trap) {
    if (uInt.x == 0) return deMandelbulb(vec3(p.x, p.z, p.y), uMisc.x, uInt.y, trap);
    if (uInt.x == 1) return deQJulia(p, uJulia, uInt.y, trap);
    if (uInt.x == 2) return deMandelbox(p, uMisc.y, uInt.y, trap);
    if (uInt.x == 3) return deMenger(p, uInt.y, trap);
    return deSierpinski(p, uInt.y, trap);
}

// ---------------------------------------------------------------- 小物
vec3 gradSample(float t) {
    float f = (t - floor(t)) * 256.0f;
    float i = floor(f);
    int i0 = int(i) & 255;
    return mix(gradAt(i0), gradAt((i0 + 1) & 255), f - i);
}

vec3 backgroundColor(vec3 rd) {
    float t = clamp(rd.y * 0.5f + 0.5f, 0.0f, 1.0f);
    return mix(vec3(uBgBottom.x, uBgBottom.y, uBgBottom.z), vec3(uBgTop.x, uBgTop.y, uBgTop.z), t);
}

vec3 calcNormal(vec3 p, float eps) {
    float tr;
    vec3 a = vec3(1.0f, -1.0f, -1.0f);
    vec3 b = vec3(-1.0f, -1.0f, 1.0f);
    vec3 c = vec3(-1.0f, 1.0f, -1.0f);
    vec3 d = vec3(1.0f, 1.0f, 1.0f);
    vec3 n = a * mapDE(p + a * eps, tr) + b * mapDE(p + b * eps, tr)
           + c * mapDE(p + c * eps, tr) + d * mapDE(p + d * eps, tr);
    float l = length(n);
    return l > 1e-12f ? n / l : vec3(0.0f, 1.0f, 0.0f);
}

float calcAO(vec3 p, vec3 n, float scale) {
    float occ = 0.0f;
    float w = 1.0f;
    float wsum = 0.0f;
    float tr;
    for (int i = 1; i <= 5; i++) {
        float h = scale * float(i);
        float d = mapDE(p + n * h, tr);
        occ += clamp((h - d) / h, 0.0f, 1.0f) * w;
        wsum += w;
        w *= 0.65f;
    }
    return clamp(1.0f - occ / wsum, 0.0f, 1.0f);
}

float softShadow(vec3 ro, vec3 rd, float mint, float maxt) {
    float res = 1.0f;
    float t = mint;
    float tr;
    for (int i = 0; i < 80; i++) {
        if (t >= maxt) break;
        float h = mapDE(ro + rd * t, tr);
        if (h < mint * 0.1f) return 0.0f;
        res = min(res, 10.0f * h / t);
        t += clamp(h, mint * 0.5f, maxt * 0.05f);
    }
    return clamp(res, 0.0f, 1.0f);
}

// ---------------------------------------------------------------- 1 本の光線
vec3 shadeRay(vec3 ro, vec3 rd, OUT(float) depth) {
    depth = -1.0f;
    vec3 bg = backgroundColor(rd);

    // 囲む球に当たらなければ背景
    float R = uMisc3.z;
    float b = dot(ro, rd);
    float h = b * b - (dot(ro, ro) - R * R);
    if (h < 0.0f) return bg;
    h = sqrt(h);
    float t1 = -b + h;
    if (t1 <= 0.0f) return bg;

    float t = max(-b - h, 0.0f);
    float pixel = 2.0f * uCamUp.w / float(uSize.y) / max(uMisc3.x, 0.05f);
    float trap = 0.0f;
    bool hit = false;
    int maxSteps = uInt.z;
    int steps = 0;
    for (int i = 0; i < maxSteps; i++) {
        float d = mapDE(ro + rd * t, trap);
        if (d < max(pixel * t, 1e-6f)) { hit = true; break; }
        t += d * 0.9f;
        if (t > t1) break;
        steps++;
    }
    if (!hit) return bg;

    depth = t;
    vec3 p = ro + rd * t;
    float eps = max(pixel * t, 1e-6f);
    vec3 n = calcNormal(p, eps * 0.5f);
    vec3 L = normalize(vec3(uLight.x, uLight.y, uLight.z));
    vec3 base = gradSample(trap * uMisc.w + uMisc2.x);
    float diff = max(dot(n, L), 0.0f);
    float sh = 1.0f;
    if (uMisc2.z > 0.5f && diff > 0.0f) sh = softShadow(p + n * (eps * 4.0f), L, eps * 4.0f, R * 2.0f);
    float ao = calcAO(p, n, eps * 12.0f);
    float stepAO = 1.0f - float(steps) / float(maxSteps);
    ao = mix(1.0f, ao * mix(1.0f, stepAO, 0.5f), uMisc2.y);
    vec3 hv = normalize(L - rd);
    float spec = pow(max(dot(n, hv), 0.0f), 48.0f) * uLight.w;
    vec3 amb = mix(vec3(uBgBottom.x, uBgBottom.y, uBgBottom.z), vec3(uBgTop.x, uBgTop.y, uBgTop.z), n.y * 0.5f + 0.5f) + vec3(0.08f);
    vec3 col = base * (amb * (0.6f * ao) + vec3(1.0f, 0.96f, 0.9f) * (diff * sh * 1.1f)) + vec3(spec * sh);
    float f = 1.0f - exp(-uMisc2.w * t / max(uMisc3.w, 1e-6f));
    return mix(col, bg, clamp(f, 0.0f, 1.0f));
}

// ---------------------------------------------------------------- 1 画素（左上が 0, 0）
vec3 shadePixel(int px, int py, OUT(float) depth) {
    int aa = max(uSize.z, 1);
    float aspect = float(uSize.x) / float(uSize.y);
    float th = uCamUp.w;
    vec3 ro = vec3(uCamPos.x, uCamPos.y, uCamPos.z);
    vec3 fwd = vec3(uCamFwd.x, uCamFwd.y, uCamFwd.z);
    vec3 right = vec3(uCamRight.x, uCamRight.y, uCamRight.z);
    vec3 up = vec3(uCamUp.x, uCamUp.y, uCamUp.z);
    vec3 acc = vec3(0.0f);
    depth = -1.0f;
    for (int sy = 0; sy < aa; sy++) {
        for (int sx = 0; sx < aa; sx++) {
            float u = (float(px) + (float(sx) + 0.5f) / float(aa)) / float(uSize.x);
            float v = (float(py) + (float(sy) + 0.5f) / float(aa)) / float(uSize.y);
            vec3 rd = normalize(fwd + right * ((2.0f * u - 1.0f) * aspect * th) + up * ((1.0f - 2.0f * v) * th));
            float d;
            acc = acc + shadeRay(ro, rd, d);
            if (sx == 0 && sy == 0) depth = d;
        }
    }
    acc = clamp(acc / float(aa * aa), vec3(0.0f), vec3(1.0f));
    return vec3(pow(acc.x, 1.0f / 2.2f), pow(acc.y, 1.0f / 2.2f), pow(acc.z, 1.0f / 2.2f));
}
