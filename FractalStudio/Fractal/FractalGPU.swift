import Foundation
import Metal

/// GPU（Metal）での摂動法フラクタル計算。
///
/// Apple の GPU は倍精度を持たないため、単精度2つ組（df32 = hi + lo）で
/// 倍精度相当（約14〜15桁）の精度を作り、CPU と同じ絵が出るようにしている。
/// 単精度そのままだと深い拡大で数％の画素が崩れることを数値実験で確認済み。
///
/// 対応するのは「摂動法が選ばれている」「z^p + c 形（p は 2 以上の整数）」
/// 「収束判定・軌道統計を使わない」場合のみ。それ以外は CPU に戻る。
final class FractalGPU {
    static let shared = FractalGPU()

    let device: MTLDevice?
    private let queue: MTLCommandQueue?
    private let pipeline: MTLComputePipelineState?
    /// 初期化に失敗した理由（UI 表示用）
    private(set) var setupError: String = ""
    /// GPU で実際に計算できた回数（CPU に落ちていないか確認する用）
    private(set) var successCount: Int = 0

    private let lock = NSLock()
    private var refBuf: MTLBuffer?
    private var outBuf: MTLBuffer?

    var isAvailable: Bool { pipeline != nil }

    // MARK: - GPU と CPU のどちらに任せるか

    /// この端末で同じ景色を計算したときの速さ（秒）。
    /// GPU は「1 回ごとの手間」と「画素あたりの計算」に分けて見積もる。速い GPU では、
    /// 小さな絵だと手間のほうが大きく、そのまま比べると大きな絵でも遅いと誤解してしまう
    struct Speed {
        var gpuFixed = 0.0
        var gpuPerPixel = 0.0
        /// CPU の倍精度（浅い拡大で使う。とても速い）
        var cpuShallow = 0.0
        /// CPU の摂動法（深い拡大で使う）
        var cpuDeep = 0.0

        func gpuTime(_ pixels: Int) -> Double { gpuFixed + gpuPerPixel * Double(pixels) }
        func cpuTime(_ pixels: Int, deep: Bool) -> Double { (deep ? cpuDeep : cpuShallow) * Double(pixels) }
        /// GPU に任せるか。同じくらいなら GPU（計算中も CPU が空くので操作が軽い）
        func prefersGPU(deep: Bool, pixels: Int) -> Bool { gpuTime(pixels) < 1.2 * cpuTime(pixels, deep: deep) }
    }

    private let speedLock = NSLock()
    private var measured: Speed?
    var speed: Speed? {
        speedLock.lock()
        defer { speedLock.unlock() }
        return measured
    }

    /// GPU の速さは端末によって 100 倍近く違い、Intel Mac の内蔵 GPU や古い iPad では
    /// 浅い拡大なら CPU のほうがずっと速い。機種名で決めつけず、小さな絵で実際に測って決める。
    /// ほかの描画と重なると正しく測れないので、描画と同じ順番待ちの列から呼ぶこと
    func measureSpeed() {
        guard isAvailable, speed == nil else { return }
        var err = ""
        var s = Settings2D()
        guard let f = FormulaEngine.compiled(s, error: &err) else { return }
        let r = Region2D(-0.6, 0, 3.6)
        /// w×h の絵を tries 回計算して、いちばん短い秒数
        func best(_ gpu: Bool, _ precision: PrecisionMode, _ w: Int, _ h: Int, tries: Int) -> Double? {
            s.useGPU = gpu
            s.precision = precision
            var t = Double.infinity
            for _ in 0..<tries {
                let t0 = Date()
                guard let m = FormulaEngine.compute(f, settings: s, region: r, baseScale: 3.6, width: w, height: h, token: nil),
                      m.gpu == gpu else { return nil }
                t = min(t, Date().timeIntervalSince(t0))
                if t > 0.1 { break }            // 遅い端末で待たせない
            }
            return t
        }
        let w = 256, h = 192, n = Double(w * h)
        guard let a = best(false, .double, w, h, tries: 2), let b = best(false, .perturbation, w, h, tries: 2),
              let g = best(true, .auto, w, h, tries: 2) else { return }
        var v = Speed(gpuFixed: 0, gpuPerPixel: g / n, cpuShallow: a / n, cpuDeep: b / n)
        // 大差で負けていなければ、もっと大きな絵（GPU で 0.08 秒ほど）でも測り、手間と計算を分ける
        if g < 8 * max(a, b) {
            let k = min(4, max(1.5, (0.08 / g).squareRoot()))
            let w2 = Int(Double(w) * k), h2 = Int(Double(h) * k), n2 = Double(w2 * h2)
            if let g2 = best(true, .auto, w2, h2, tries: 2) {
                // 小さいほうが不自然に遅く出たときのために、傾きは大きいほうの半分を下限にする
                v.gpuPerPixel = max((g2 - g) / (n2 - n), 0.5 * g2 / n2)
                v.gpuFixed = max(0, g2 - v.gpuPerPixel * n2)
            }
        }
        speedLock.lock()
        measured = v
        speedLock.unlock()
    }

    /// この条件で GPU を使うか
    func shouldUse(_ s: Settings2D, region: Region2D, width: Int, height: Int) -> Bool {
        guard s.useGPU, isAvailable else { return false }
        if s.gpu == true { return true }                     // 使う人が自分でオンにした
        // CPU が倍精度で計算できる浅さか（C 側 fc_job_create の判定と同じ）
        let mag = max(1, abs(region.cxDouble), abs(region.cyDouble))
        let deep = region.scale / Double(max(1, width)) <= mag * 4e-14
        // まだ測っていないうちは、CPU が苦手な深い拡大だけ GPU に任せる
        return speed?.prefersGPU(deep: deep, pixels: width * height) ?? deep
    }

    /// GPU カーネルに渡す定数。Metal 側の struct PP と並び順・型を一致させること
    private struct PP {
        var width: UInt32 = 0
        var height: UInt32 = 0
        var yOffset: UInt32 = 0
        var rows: UInt32 = 0
        var maxIter: UInt32 = 0
        var refLen: Int32 = 0
        var power: Int32 = 2
        var julia: Int32 = 0
        var scaleHi: Float = 0, scaleLo: Float = 0
        var invScaleHi: Float = 0, invScaleLo: Float = 0
        var invWHi: Float = 0, invWLo: Float = 0
        var invHHi: Float = 0, invHLo: Float = 0
        var aspectHi: Float = 0, aspectLo: Float = 0
        var bailout2: Float = 0
        var logBailout: Float = 0
        var logPower: Float = 0
    }

    private init() {
        let d = MTLCreateSystemDefaultDevice()
        device = d
        queue = d?.makeCommandQueue()
        var p: MTLComputePipelineState? = nil
        var err = ""
        if let d {
            // df32 は丸め誤差そのものを計算に使うので、fast-math で式を書き換えられると壊れる。
            // 既定ライブラリではなく実行時コンパイルにして数学モードを明示する。
            // fastMathEnabled = false は mathMode を safe、浮動小数点関数を precise にする。
            // macOS 15 以降では mathMode に置き換えられた（非推奨の警告が出るだけで動作は同じ）
            let opt = MTLCompileOptions()
            opt.fastMathEnabled = false
            do {
                let lib = try d.makeLibrary(source: FractalGPU.source, options: opt)
                if let f = lib.makeFunction(name: "perturb_df") {
                    p = try d.makeComputePipelineState(function: f)
                } else {
                    err = T("カーネル perturb_df が見つかりません")
                }
            } catch {
                err = error.localizedDescription
            }
        } else {
            err = T("Metal 対応の GPU が見つかりません")
        }
        pipeline = p
        setupError = err
    }

    private static func split(_ x: Double) -> (Float, Float) {
        let h = Float(x)
        return (h, Float(x - Double(h)))
    }

    /// job を GPU で計算する。対応外・失敗時は nil を返す（呼び出し側で CPU に切り替える）
    func render(job: OpaquePointer, settings s: Settings2D, scale: Double, maxIter: Int,
                width w: Int, height h: Int, token: CancelToken?) -> [Float]? {
        guard let pipeline, let queue, let device, w > 0, h > 0 else { return nil }
        let power = Int(fc_job_gpu_power(job))
        guard power >= 2 else { return nil }
        guard scale > 1e-34, scale.isFinite else { return nil }   // 単精度で表せる範囲まで

        // 参照軌道を倍精度で受け取り、hi/lo の2つの単精度に分けて GPU に渡す
        let m = Int(fc_job_ref_length(job))
        guard m >= 1 else { return nil }
        let n = m + 1
        var dref = [Double](repeating: 0, count: n * 2)
        let got = dref.withUnsafeMutableBufferPointer { b -> Int in
            guard let p = b.baseAddress else { return 0 }
            return Int(fc_job_ref_copy_double(job, p, Int32(n)))
        }
        guard got == n else { return nil }
        var ref = [Float](repeating: 0, count: n * 4)
        for i in 0..<n {
            let x = dref[2 * i], y = dref[2 * i + 1]
            let xh = Float(x), yh = Float(y)
            ref[4 * i + 0] = xh
            ref[4 * i + 1] = yh
            ref[4 * i + 2] = Float(x - Double(xh))
            ref[4 * i + 3] = Float(y - Double(yh))
        }

        lock.lock()
        defer { lock.unlock() }

        let refBytes = ref.count * 4
        if refBuf == nil || refBuf!.length < refBytes {
            refBuf = device.makeBuffer(length: max(refBytes, 1 << 16), options: .storageModeShared)
        }
        let outBytes = w * h * 4
        guard outBytes <= device.maxBufferLength, refBytes <= device.maxBufferLength else { return nil }
        if outBuf == nil || outBuf!.length < outBytes {
            outBuf = device.makeBuffer(length: max(outBytes, 1 << 16), options: .storageModeShared)
        }
        guard let rb = refBuf, let ob = outBuf else { return nil }
        ref.withUnsafeBytes { src in
            if let p = src.baseAddress { memcpy(rb.contents(), p, refBytes) }
        }

        var pp = PP()
        pp.width = UInt32(w)
        pp.height = UInt32(h)
        pp.maxIter = UInt32(max(1, maxIter))
        pp.refLen = Int32(m)
        pp.power = Int32(power)
        pp.julia = s.julia ? 1 : 0
        (pp.scaleHi, pp.scaleLo) = FractalGPU.split(scale)
        (pp.invScaleHi, pp.invScaleLo) = FractalGPU.split(1 / scale)
        (pp.invWHi, pp.invWLo) = FractalGPU.split(1 / Double(w))
        (pp.invHHi, pp.invHLo) = FractalGPU.split(1 / Double(h))
        (pp.aspectHi, pp.aspectLo) = FractalGPU.split(Double(h) / Double(w))
        pp.bailout2 = Float(s.bailout * s.bailout)
        pp.logBailout = Float(log(max(s.bailout, 1.0000001)))
        pp.logPower = Float(log(Double(power)))

        // 1回の投入が長すぎると画面が固まるので行帯に分けて投入する
        let budget = 2_000_000_000.0
        let band = Int(budget / (Double(w) * Double(max(1, maxIter))))
        var pacer = GPUDispatch.Pacer(most: max(1, min(h, band)), first: band / 64)

        var y = 0
        while y < h {
            if let token, token.isCancelled { return nil }
            let rows = min(pacer.rows, h - y)
            pp.yOffset = UInt32(y)
            pp.rows = UInt32(rows)
            guard let cb = queue.makeCommandBuffer(), let enc = cb.makeComputeCommandEncoder() else { return nil }
            enc.setComputePipelineState(pipeline)
            enc.setBuffer(rb, offset: 0, index: 0)
            enc.setBuffer(ob, offset: 0, index: 1)
            withUnsafeBytes(of: &pp) { raw in
                enc.setBytes(raw.baseAddress!, length: raw.count, index: 2)
            }
            GPUDispatch.run(enc, pipeline, width: w, height: rows, side: 8)
            enc.endEncoding()
            let t0 = Date()
            cb.commit()
            cb.waitUntilCompleted()
            if cb.status != .completed { return nil }
            pacer.took(Date().timeIntervalSince(t0))
            y += rows
            token?.step(rows, of: h)
        }
        if let token, token.isCancelled { return nil }

        var out = [Float](repeating: -1, count: w * h)
        out.withUnsafeMutableBytes { dst in
            if let p = dst.baseAddress { memcpy(p, ob.contents(), outBytes) }
        }
        successCount += 1
        return out
    }

    // MARK: - Metal カーネル

    private static let source = """
    #include <metal_stdlib>
    using namespace metal;

    struct PP {
        uint  width;
        uint  height;
        uint  yOffset;
        uint  rows;
        uint  maxIter;
        int   refLen;
        int   power;
        int   julia;
        float scaleHi, scaleLo;
        float invScaleHi, invScaleLo;
        float invWHi, invWLo;
        float invHHi, invHLo;
        float aspectHi, aspectLo;
        float bailout2;
        float logBailout;
        float logPower;
    };

    // ---- 単精度2つ組（df32）。hi + lo で倍精度相当の精度を持つ ----
    struct df { float h; float l; };

    inline df mk(float h, float l)  { df r; r.h = h; r.l = l;    return r; }
    inline df mk1(float h)          { df r; r.h = h; r.l = 0.0f; return r; }

    // |a| >= |b| が保証された場合の和
    inline df qts(float a, float b) {
        float s = a + b;
        df r; r.h = s; r.l = b - (s - a); return r;
    }
    inline df ts(float a, float b) {
        float s = a + b;
        float bb = s - a;
        df r; r.h = s; r.l = (a - (s - bb)) + (b - bb); return r;
    }
    // 積とその丸め誤差（fma が単一丸めであることを利用）
    inline df tp(float a, float b) {
        float p = a * b;
        df r; r.h = p; r.l = fma(a, b, -p); return r;
    }
    inline df dadd(df a, df b) {
        df s = ts(a.h, b.h);
        return qts(s.h, s.l + (a.l + b.l));
    }
    inline df dneg(df a) { return mk(-a.h, -a.l); }
    inline df dsub(df a, df b) { return dadd(a, dneg(b)); }
    inline df dmul(df a, df b) {
        df p = tp(a.h, b.h);
        return qts(p.h, p.l + (a.h * b.l + a.l * b.h));
    }
    inline float dval(df a) { return a.h + a.l; }

    kernel void perturb_df(device const float4 *zref [[buffer(0)]],
                           device float        *out  [[buffer(1)]],
                           constant PP         &P    [[buffer(2)]],
                           uint2 gid [[thread_position_in_grid]])
    {
        if (gid.x >= P.width || gid.y >= P.rows) return;
        uint py = P.yOffset + gid.y;
        if (py >= P.height) return;

        df sc  = mk(P.scaleHi, P.scaleLo);
        df isc = mk(P.invScaleHi, P.invScaleLo);

        // C 側 pixel_offsets と同じ画素オフセット（scale で割った正規化値）
        df ux = dadd(dmul(mk1((float)gid.x + 0.5f), mk(P.invWHi, P.invWLo)), mk1(-0.5f));
        df uy = dmul(dsub(mk1(0.5f), dmul(mk1((float)py + 0.5f), mk(P.invHHi, P.invHLo))),
                     mk(P.aspectHi, P.aspectLo));

        df Wx = mk1(0.0f), Wy = mk1(0.0f), Ux = ux, Uy = uy;
        if (P.julia != 0) { Wx = ux; Wy = uy; Ux = mk1(0.0f); Uy = mk1(0.0f); }

        int m = 0;
        const int M = P.refLen;
        float res = -1.0f;

        for (uint it = 0; it < P.maxIter; it++) {
            float4 zr = zref[m];
            df zx = mk(zr.x, zr.z), zy = mk(zr.y, zr.w);
            df swx = dmul(Wx, sc), swy = dmul(Wy, sc);          // dz = s·W

            // (Z+dz)^p - Z^p = dz·S。S は Horner 法で：Pp=Z+dz, S=1, Aj=1,
            // k=1..p-1 で Aj*=Z, S=Pp·S+Aj （C 側 fast>=3 の式と同じ。p=2 でも一致）
            df ppx = dadd(zx, swx), ppy = dadd(zy, swy);
            df sx = mk1(1.0f), sy = mk1(0.0f), jx = mk1(1.0f), jy = mk1(0.0f);
            for (int k = 1; k < P.power; k++) {
                df t1 = dsub(dmul(jx, zx), dmul(jy, zy));
                df t2 = dadd(dmul(jx, zy), dmul(jy, zx));
                jx = t1; jy = t2;
                df u1 = dadd(dsub(dmul(ppx, sx), dmul(ppy, sy)), jx);
                df u2 = dadd(dadd(dmul(ppx, sy), dmul(ppy, sx)), jy);
                sx = u1; sy = u2;
            }
            // dz' = dz·S + dc の両辺を s で割って W' = W·S + U
            df nx = dadd(dsub(dmul(Wx, sx), dmul(Wy, sy)), Ux);
            df ny = dadd(dadd(dmul(Wx, sy), dmul(Wy, sx)), Uy);
            Wx = nx; Wy = ny;
            m++;

            float4 zr2 = zref[m];
            df dxs = dmul(Wx, sc), dys = dmul(Wy, sc);
            df fx = dadd(mk(zr2.x, zr2.z), dxs);
            df fy = dadd(mk(zr2.y, zr2.w), dys);
            float fxf = dval(fx), fyf = dval(fy);
            float r2 = fxf * fxf + fyf * fyf;

            if (!isfinite(r2)) { res = (float)it; break; }
            if (r2 > P.bailout2) {
                float lz = 0.5f * log(r2);
                float v = (float)it + 1.0f - log(max(lz / P.logBailout, 1e-12f)) / P.logPower;
                res = max(v, 0.0f);
                break;
            }

            // リベース（Zhuoran 法）。|z| と |dz| の二乗はアンダーフローしうるので
            // 最大成分で正規化してから比較する
            bool reb = (m >= M);
            if (!reb) {
                float dxf = dval(dxs), dyf = dval(dys);
                float e = max(max(fabs(fxf), fabs(fyf)), max(fabs(dxf), fabs(dyf)));
                if (e > 0.0f) {
                    float iv = 1.0f / e;
                    float a = fxf * iv, b = fyf * iv, c = dxf * iv, d = dyf * iv;
                    reb = (a * a + b * b) < (c * c + d * d);
                }
            }
            if (reb) {
                float4 z0 = zref[0];
                Wx = dmul(dsub(fx, mk(z0.x, z0.z)), isc);
                Wy = dmul(dsub(fy, mk(z0.y, z0.w)), isc);
                m = 0;
            }
        }
        out[py * P.width + gid.x] = res;
    }
    """
}
