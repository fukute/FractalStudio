#include <metal_stdlib>
using namespace metal;

// Swift 側 Params3D と同一レイアウト
struct Params3D {
    float4 camPos;
    float4 camFwd;
    float4 camRight;
    float4 camUp;      // w = tan(fov/2)
    float4 juliaC;
    float4 lightDir;   // xyz = 光源方向, w = 鏡面反射
    float4 bgTop;
    float4 bgBottom;
    float4 misc;       // x power, y boxScale, z heightScale, w colorDensity
    float4 misc2;      // x colorOffset, y ao, z shadows, w fog
    float4 misc3;      // x detail, y maxDist, z boundRadius, w camDistance
    int4   ip;         // x type, y maxIter, z maxSteps, w width
    int4   ip2;        // x height, y aa, z yOffset, w gradientCount
    int4   ip3;        // x rowsInStrip
};

static float mod2(float x) { return x - 2.0 * floor(x * 0.5); }

// ---------------- 距離推定関数 ----------------

static float deMandelbulb(float3 pos, float power, int iters, thread float &trap) {
    float3 z = pos;
    float dr = 1.0;
    float r = length(z);
    trap = 1e10;
    for (int i = 0; i < iters; i++) {
        r = length(z);
        if (r > 2.0) break;
        r = max(r, 1e-7);
        float theta = acos(clamp(z.z / r, -1.0, 1.0));
        float phi = atan2(z.y, z.x);
        dr = pow(r, power - 1.0) * power * dr + 1.0;
        float zr = pow(r, power);
        theta *= power;
        phi *= power;
        z = zr * float3(sin(theta) * cos(phi), sin(phi) * sin(theta), cos(theta)) + pos;
        trap = min(trap, length(z));
    }
    r = max(r, 1e-7);
    return 0.5 * log(r) * r / dr;
}

static float deQJulia(float3 p, float4 c, int iters, thread float &trap) {
    float4 z = float4(p, 0.0);
    float md2 = 1.0;
    float mz2 = dot(z, z);
    trap = 1e10;
    for (int i = 0; i < iters; i++) {
        md2 *= 4.0 * mz2;
        float3 v = z.yzw;
        z = float4(z.x * z.x - dot(v, v), 2.0 * z.x * v) + c;
        mz2 = dot(z, z);
        trap = min(trap, mz2);
        if (mz2 > 4.0) break;
    }
    mz2 = max(mz2, 1e-12);
    return 0.25 * sqrt(mz2 / md2) * log(mz2);
}

static float deMandelbox(float3 p, float scale, int iters, thread float &trap) {
    float3 z = p;
    float dr = 1.0;
    trap = 1e10;
    for (int i = 0; i < iters; i++) {
        z = clamp(z, float3(-1.0), float3(1.0)) * 2.0 - z;
        float r2 = dot(z, z);
        if (r2 < 0.25) {
            z *= 4.0;
            dr *= 4.0;
        } else if (r2 < 1.0) {
            float k = 1.0 / r2;
            z *= k;
            dr *= k;
        }
        z = z * scale + p;
        dr = dr * abs(scale) + 1.0;
        trap = min(trap, r2);
    }
    return length(z) / abs(dr);
}

static float sdBox(float3 p, float3 b) {
    float3 d = abs(p) - b;
    return min(max(d.x, max(d.y, d.z)), 0.0) + length(max(d, float3(0.0)));
}

static float deMenger(float3 p, int iters, thread float &trap) {
    float d = sdBox(p, float3(1.0));
    float s = 1.0;
    trap = 0.0;
    for (int m = 0; m < iters; m++) {
        float3 ps = p * s;
        float3 a = float3(mod2(ps.x), mod2(ps.y), mod2(ps.z)) - 1.0;
        s *= 3.0;
        float3 r = abs(1.0 - 3.0 * abs(a));
        float da = max(r.x, r.y);
        float db = max(r.y, r.z);
        float dc = max(r.z, r.x);
        float c = (min(da, min(db, dc)) - 1.0) / s;
        if (c > d) {
            d = c;
            trap = float(m + 1) / float(iters) + 0.15 * length(a);
        }
    }
    return d;
}

static float deSierpinski(float3 zin, int iters, thread float &trap) {
    float3 z = zin;
    const float scale = 2.0;
    int n = 0;
    trap = 1e10;
    for (n = 0; n < iters; n++) {
        if (z.x + z.y < 0.0) { float t = z.x; z.x = -z.y; z.y = -t; }
        if (z.x + z.z < 0.0) { float t = z.x; z.x = -z.z; z.z = -t; }
        if (z.y + z.z < 0.0) { float t = z.y; z.y = -z.z; z.z = -t; }
        z = z * scale - float3(1.0) * (scale - 1.0);
        trap = min(trap, dot(z, z));
    }
    return length(z) * pow(scale, -float(n));
}

static float mapDE(float3 p, constant Params3D &P, thread float &trap) {
    switch (P.ip.x) {
        case 0: return deMandelbulb(float3(p.x, p.z, p.y), P.misc.x, P.ip.y, trap);
        case 1: return deQJulia(p, P.juliaC, P.ip.y, trap);
        case 2: return deMandelbox(p, P.misc.y, P.ip.y, trap);
        case 3: return deMenger(p, P.ip.y, trap);
        default: return deSierpinski(p, P.ip.y, trap);
    }
}

// ---------------- ユーティリティ ----------------

static bool sphereHit(float3 ro, float3 rd, float R, thread float &t0, thread float &t1) {
    float b = dot(ro, rd);
    float c = dot(ro, ro) - R * R;
    float h = b * b - c;
    if (h < 0.0) return false;
    h = sqrt(h);
    t0 = -b - h;
    t1 = -b + h;
    return t1 > 0.0;
}

static float3 gradSample(constant float4 *g, int n, float t) {
    t = t - floor(t);
    float f = t * float(n);
    int i0 = int(f) % n;
    int i1 = (i0 + 1) % n;
    float u = f - floor(f);
    return mix(g[i0].xyz, g[i1].xyz, u);
}

static float3 background(float3 rd, constant Params3D &P) {
    float t = clamp(rd.y * 0.5 + 0.5, 0.0, 1.0);
    return mix(P.bgBottom.xyz, P.bgTop.xyz, t);
}

static float3 calcNormal(float3 p, float eps, constant Params3D &P) {
    float tr;
    const float2 k = float2(1.0, -1.0);
    float3 n = k.xyy * mapDE(p + k.xyy * eps, P, tr) +
               k.yyx * mapDE(p + k.yyx * eps, P, tr) +
               k.yxy * mapDE(p + k.yxy * eps, P, tr) +
               k.xxx * mapDE(p + k.xxx * eps, P, tr);
    float l = length(n);
    return l > 1e-12 ? n / l : float3(0.0, 1.0, 0.0);
}

static float calcAO(float3 p, float3 n, float scale, constant Params3D &P) {
    float occ = 0.0;
    float w = 1.0;
    float wsum = 0.0;
    float tr;
    for (int i = 1; i <= 5; i++) {
        float h = scale * float(i);
        float d = mapDE(p + n * h, P, tr);
        occ += clamp((h - d) / h, 0.0, 1.0) * w;
        wsum += w;
        w *= 0.65;
    }
    return clamp(1.0 - occ / wsum, 0.0, 1.0);
}

static float softShadow(float3 ro, float3 rd, float mint, float maxt, constant Params3D &P) {
    float res = 1.0;
    float t = mint;
    float tr;
    for (int i = 0; i < 80 && t < maxt; i++) {
        float h = mapDE(ro + rd * t, P, tr);
        if (h < mint * 0.1) return 0.0;
        res = min(res, 10.0 * h / t);
        t += clamp(h, mint * 0.5, maxt * 0.05);
    }
    return clamp(res, 0.0, 1.0);
}

// ---------------- 距離推定フラクタルのシェーディング ----------------

static float3 shadeDE(float3 ro, float3 rd, constant Params3D &P, constant float4 *grad, thread float &depth) {
    depth = -1.0;
    float3 bg = background(rd, P);
    float R = P.misc3.z;
    float t0, t1;
    if (!sphereHit(ro, rd, R, t0, t1)) return bg;
    float t = max(t0, 0.0);
    float pixel = 2.0 * P.camUp.w / float(P.ip2.x) / max(P.misc3.x, 0.05);
    float trap = 0.0;
    bool hit = false;
    int maxSteps = P.ip.z;
    int steps = 0;
    for (steps = 0; steps < maxSteps; steps++) {
        float3 p = ro + rd * t;
        float d = mapDE(p, P, trap);
        float eps = max(pixel * t, 1e-6);
        if (d < eps) { hit = true; break; }
        t += d * 0.9;
        if (t > t1) break;
    }
    if (!hit) return bg;

    depth = t;
    float3 p = ro + rd * t;
    float eps = max(pixel * t, 1e-6);
    float tr;
    mapDE(p, P, tr);
    float3 n = calcNormal(p, eps * 0.5, P);
    float3 L = normalize(P.lightDir.xyz);
    float3 base = gradSample(grad, P.ip2.w, tr * P.misc.w + P.misc2.x);
    float diff = max(dot(n, L), 0.0);
    float sh = 1.0;
    if (P.misc2.z > 0.5 && diff > 0.0) {
        sh = softShadow(p + n * eps * 4.0, L, eps * 4.0, R * 2.0, P);
    }
    float ao = calcAO(p, n, eps * 12.0, P);
    float stepAO = 1.0 - float(steps) / float(maxSteps);
    ao = mix(1.0, ao * mix(1.0, stepAO, 0.5), P.misc2.y);
    float3 hv = normalize(L - rd);
    float spec = pow(max(dot(n, hv), 0.0), 48.0) * P.lightDir.w;
    float3 amb = mix(P.bgBottom.xyz, P.bgTop.xyz, n.y * 0.5 + 0.5) + float3(0.08);
    float3 col = base * (amb * 0.6 * ao + diff * sh * float3(1.0, 0.96, 0.9) * 1.1) + spec * sh;
    float f = 1.0 - exp(-P.misc2.w * t / max(P.misc3.w, 1e-6));
    return mix(col, bg, clamp(f, 0.0, 1.0));
}

// ---------------- 2Dフラクタルの地形化（ハイトフィールド） ----------------

static float reliefH(float2 xz, constant Params3D &P, thread float &sm) {
    float2 z, c;
    if (P.ip.x == 6) { z = xz; c = P.juliaC.xy; }
    else { z = float2(0.0); c = xz; }
    int maxIt = P.ip.y;
    int i = 0;
    float r2 = 0.0;
    for (i = 0; i < maxIt; i++) {
        z = float2(z.x * z.x - z.y * z.y, 2.0 * z.x * z.y) + c;
        r2 = dot(z, z);
        if (r2 > 256.0) break;
    }
    float hs = P.misc.z;
    if (i >= maxIt) { sm = -1.0; return hs; }
    sm = float(i) + 1.0 - log2(max(0.5 * log(r2), 1e-6));
    sm = max(sm, 0.0);
    float v = log(1.0 + sm) / log(1.0 + float(maxIt));
    return hs * clamp(v, 0.0, 1.0);
}

static float3 shadeRelief(float3 ro, float3 rd, constant Params3D &P, constant float4 *grad, thread float &depth) {
    depth = -1.0;
    float3 bg = background(rd, P);
    float hs = P.misc.z;
    float camD = max(P.misc3.w, 1e-6);
    float tStart = 0.0;
    float tEnd = P.misc3.y;
    if (ro.y > hs) {
        if (rd.y >= 0.0) return bg;
        tStart = (ro.y - hs) / -rd.y;
    }
    if (rd.y < 0.0) tEnd = min(tEnd, ro.y / -rd.y + 1e-4);
    float t = tStart;
    float sm = 0.0;
    bool hit = false;
    float prevT = t;
    int maxSteps = P.ip.z * 3;
    for (int i = 0; i < maxSteps; i++) {
        float3 p = ro + rd * t;
        float h = reliefH(p.xz, P, sm);
        float diff = p.y - h;
        if (diff <= 0.0) {
            hit = true;
            float a = prevT, b = t;
            for (int k = 0; k < 8; k++) {
                float m = 0.5 * (a + b);
                float3 q = ro + rd * m;
                float hq = reliefH(q.xz, P, sm);
                if (q.y - hq <= 0.0) b = m; else a = m;
            }
            t = b;
            break;
        }
        prevT = t;
        t += max(diff * 0.35, camD * 0.0008 + t * 0.0012 / max(P.misc3.x, 0.05));
        if (t > tEnd) {
            if (rd.y < 0.0) { t = tEnd; hit = true; }
            break;
        }
    }
    if (!hit) return bg;
    depth = t;
    float3 p = ro + rd * t;
    float smv;
    float h0 = reliefH(p.xz, P, smv);
    float e = max(0.0015 * t, 1e-6);
    float sd;
    float hx = reliefH(p.xz + float2(e, 0.0), P, sd);
    float hz = reliefH(p.xz + float2(0.0, e), P, sd);
    float3 n = normalize(float3(-(hx - h0) / e, 1.0, -(hz - h0) / e));
    float3 base = (smv < 0.0) ? float3(0.015) : gradSample(grad, P.ip2.w, sqrt(smv) * P.misc.w * 0.25 + P.misc2.x);
    float3 L = normalize(P.lightDir.xyz);
    float diff = max(dot(n, L), 0.0);
    float3 hv = normalize(L - rd);
    float spec = pow(max(dot(n, hv), 0.0), 32.0) * P.lightDir.w * 0.5;
    float ao = mix(1.0, 0.55 + 0.45 * clamp(h0 / max(hs, 1e-6), 0.0, 1.0), P.misc2.y);
    float3 amb = mix(P.bgBottom.xyz, P.bgTop.xyz, 0.7) + float3(0.08);
    float3 col = base * (amb * 0.6 * ao + diff * 1.1) + spec;
    float f = 1.0 - exp(-P.misc2.w * t / camD);
    return mix(col, bg, clamp(f, 0.0, 1.0));
}

// ---------------- カーネル ----------------

kernel void raymarch(constant Params3D &P [[buffer(0)]],
                     device uint *colorOut [[buffer(1)]],
                     constant float4 *grad [[buffer(2)]],
                     device float *depthOut [[buffer(3)]],
                     uint2 gid [[thread_position_in_grid]])
{
    int W = P.ip.w;
    int H = P.ip2.x;
    if (int(gid.y) >= P.ip3.x) return;
    int px = int(gid.x);
    int py = int(gid.y) + P.ip2.z;
    if (px >= W || py >= H) return;
    int aa = max(P.ip2.y, 1);
    float aspect = float(W) / float(H);
    float th = P.camUp.w;
    float3 acc = float3(0.0);
    float firstDepth = -1.0;
    for (int sy = 0; sy < aa; sy++) {
        for (int sx = 0; sx < aa; sx++) {
            float2 off = (float2(float(sx), float(sy)) + 0.5) / float(aa);
            float u = (float(px) + off.x) / float(W);
            float v = (float(py) + off.y) / float(H);
            float3 rd = normalize(P.camFwd.xyz
                                  + (2.0 * u - 1.0) * aspect * th * P.camRight.xyz
                                  + (1.0 - 2.0 * v) * th * P.camUp.xyz);
            float depth = -1.0;
            float3 col;
            if (P.ip.x >= 5) {
                col = shadeRelief(P.camPos.xyz, rd, P, grad, depth);
            } else {
                col = shadeDE(P.camPos.xyz, rd, P, grad, depth);
            }
            if (sx == 0 && sy == 0) firstDepth = depth;
            acc += col;
        }
    }
    acc /= float(aa * aa);
    acc = pow(clamp(acc, float3(0.0), float3(1.0)), float3(1.0 / 2.2));
    uint r = uint(acc.x * 255.0 + 0.5);
    uint g = uint(acc.y * 255.0 + 0.5);
    uint b = uint(acc.z * 255.0 + 0.5);
    colorOut[py * W + px] = r | (g << 8) | (b << 16) | (0xFFu << 24);
    depthOut[py * W + px] = firstDepth;
}
