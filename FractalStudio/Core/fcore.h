// Fractal Studio C コア（Swift からブリッジングヘッダ経由で利用）
#ifndef FCORE_H
#define FCORE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// ============ 2D 数式フラクタル ============

typedef struct fc_formula fc_formula;

/// 数式をコンパイル。z0expr はマンデルブロ型の初期値（c の式。NULL/空なら 0）
/// 失敗時は NULL を返し err にメッセージ
fc_formula *fc_formula_compile(const char *expr, const char *z0expr, char *err, int errlen);
void fc_formula_free(fc_formula *f);
/// 摂動法（無制限ズーム）に対応した式か
int fc_formula_perturbable(const fc_formula *f);

typedef struct {
    int julia;          // 0: c = 画素（マンデルブロ型）, 1: z0 = 画素（ジュリア型）
    double cRe, cIm;    // ジュリア型の定数 c
    int convergence;    // 0: 発散判定, 1: 収束判定（ニュートン法など）
    double bailout;     // 脱出半径
    double epsilon;     // 収束判定の閾値
    int maxIter;
    int precision;      // 0 自動, 1 倍精度, 2 4倍精度(double-double), 3 摂動法(多倍長参照軌道)
    // ---- 軌道統計による着色（feat 出力）----
    // 0 なし, 1 点トラップ, 2 十字トラップ(ピックオーバーの茎), 3 円環トラップ, 4 ガウス整数トラップ,
    // 5 ストライプ平均, 6 三角不等式平均(TIA), 7 曲率平均, 8 指数平滑化, 9 二値分解, 10 最終偏角(外角),
    // 11 軌道の総移動距離
    int orbitStat;
    double trapX, trapY;   // トラップの中心
    double trapR;          // 円環トラップの半径
    double stripe;         // ストライプ密度
    // 内部（集合の中）の点を周期で早く打ち切る。0 なし, 1 あり（既定で使うと大幅に速い）
    int periodicity;
    double periodEps2;   // 周期と見なす距離の2乗（0 で自動）
} fc_params;

typedef struct fc_job fc_job;

/// 参照軌道などを準備（cx, cy は10進文字列で任意桁）
fc_job *fc_job_create(const fc_formula *f, const fc_params *p, const char *cx, const char *cy,
                      double scale, int width, int height, const volatile int *cancel);
/// 1行計算（スレッド安全）。values: 平滑化反復値（内部は -1）, aux: 収束時の偏角(0..1) 等
void fc_job_row(const fc_job *job, int y, float *values, float *aux);
/// feat: orbitStat で選んだ軌道統計値（内部の点も計算）。NULL 可
void fc_job_row2(const fc_job *job, int y, float *values, float *aux, float *feat);
/// 画素を選んで計算する（count 個の (xs[i], ys[i])）。適応的なアンチエイリアス用
void fc_job_pixels(const fc_job *job, const int *xs, const int *ys, int count,
                   float *values, float *aux, float *feat);
int fc_job_method(const fc_job *job);      // 1 倍精度, 2 4倍精度, 3 摂動法
int fc_job_digits(const fc_job *job);      // 参照軌道の有効桁数(10進)
int fc_job_ref_length(const fc_job *job);
/// 参照軌道を単精度で取り出す（GPU 用）。戻り値は取り出した組数
int fc_job_ref_copy(const fc_job *job, float *out, int maxPairs);
/// 参照軌道を倍精度で取り出す（GPU へ hi/lo に分けて渡す用）
int fc_job_ref_copy_double(const fc_job *job, double *out, int maxPairs);
/// GPU（df32 摂動）で計算可能なら冪指数（2 以上）、不可なら 0
int fc_job_gpu_power(const fc_job *job);
/// 式が GPU 向きなら冪指数（2 以上）、不可なら 0（job を作る前の判定用）
int fc_formula_gpu_power(const fc_formula *formula);
void fc_job_free(fc_job *job);

/// 多倍長10進文字列の演算
int fc_bf_offset(const char *x, double delta, int digits, char *out, int outlen);         // x + delta
int fc_bf_lerp(const char *a, const char *b, double w, int digits, char *out, int outlen); // a + (b-a)*w
double fc_bf_diff(const char *a, const char *b);                                           // a - b

/// 核探索：中心 (cx, cy)・半径 radius の正方形の中にある最小周期のミニ集合の中心（核）を
/// ニュートン法で求める。式は z^power + c。戻り値は周期（0 = 見つからない）。
/// sizeLog10 にはミニ集合の大きさ（全体のマンデルブロ集合を 1 としたときの倍率）の常用対数が入る
int fc_nucleus_find(const char *cx, const char *cy, double radius, int power, int maxPeriod,
                    char *outX, char *outY, int outlen, double *sizeLog10, double *sizeAngle,
                    const volatile int *cancel);

// ============ 高低差（ハイトフィールド）3D ============

/// 地形のまわりに置く、粗くて広い地形 1 枚（画面いっぱいまで描くため）
typedef struct {
    const float *height, *color, *ao, *blockMax;
    int gw, gh;
    float x0, z0, cell;         // 左上の角と 1 セルの大きさ（ワールド座標）
} fc_hf_layer;
#define FC_HF_OUTER 3
#define FC_HF_WIN 3

typedef void (*fc_sky_fn)(void *ctx, const float rd[3], float out[3]);

typedef struct {
    int gw, gh;                 // グリッドサイズ
    const float *height;        // gw*gh, 0..1
    const float *color;         // gw*gh*3 （線形RGB）
    const float *ao;            // gw*gh（NULL 可）
    const float *blockMax;      // fc_hf_build_blocks の結果
    int blockSize;
    float heightScale;          // 高さの倍率（ワールド単位, 横幅=2*gw/gh）
    int columns;                // 1: 柱状（平らな天面）, 0: なめらか
    float camPos[3], camFwd[3], camRight[3], camUp[3];
    float tanHalf;
    float light[3];             // 光源方向（正規化）
    float sunColor[3];
    float ambient, diffuse, specular, shininess;
    int shadows;
    float shadowFill;          // 影に残す直射光の割合（0 = 真っ黒、0.2 程度が自然）
    float fill;                // 環境光。背景の色によらない白い光で、日の当たらない面も見えるようにする（0 = なし）
    float brightness;          // 暗い所ほど強く持ち上げる（1 でそのまま、0 も 1 とみなす）
    float strataAmt;           // 地層の強さ。垂直な崖はセル単位の色では横縞を描けないので描画側で付ける
    float strataN;             // 層の数（正規化高さ 1 あたり）
    float strataScale;         // world の y → 正規化高さ に直す係数
    float strataCol[12];       // 地層 4 色 × RGB（線形）
    float fogDensity;           // 距離霧
    float heightFog;            // 高さ霧の濃さ（谷の霧）
    float heightFogFalloff;
    float fogColor[3];
    float bgTop[3], bgBottom[3];
    float sunGlow;              // 空の太陽の輝き
    int waterOn;
    float waterLevel;           // 0..1（高さ倍率を掛ける前）
    float waterDeep[3], waterShallow[3];
    float sideDarken;           // 柱の側面を暗く
    int supersample;            // 1 画素を n×n 点で描く（1〜4）
    fc_sky_fn sky;              // NULL ならグラデーション
    void *skyCtx;
    float waveAmp;              // 水面の波（0 でさざ波のみ）
    float waveFreq;
    float normalEps;        // 法線を求める幅（セル単位、0 なら 0.75）。大きいほど陰影がやわらか
    // 見えている所だけの細かい地形（手前から奥へ 3 枚まで。0 枚なら使わない）。fc_hf_plan_window で決める
    int nWin;
    fc_hf_layer win[FC_HF_WIN];
    // まわりの地形。内側から順に、前の 1 枚をすっぽり含む（0 枚なら地形の外は背景）
    int nOuter;
    fc_hf_layer outer[FC_HF_OUTER];
} fc_hf_params;

/// 細かい地形を置く範囲（ワールド座標。x は -gw/gh〜gw/gh、z は -1〜1）
typedef struct {
    int gw, gh;
    float x0, z0;               // 左上の角
    float cell;                 // 1 セルの大きさ
    float core[4];              // 余白を除いた範囲 x0,z0,x1,z1（作り直しの要否を見るため）
} fc_hf_window;

int fc_hf_block_count(int gw, int gh, int bs);
void fc_hf_build_blocks(int gw, int gh, const float *h, int bs, float *out);
/// 3×3 の最小（wantMax なら最大）。行 y0..y1-1。最小→最大の順にかけると、3 マスより細い突起が消える
void fc_hf_extreme_rows(int gw, int gh, const float *src, int wantMax, float *dst, int y0, int y1);
void fc_hf_compute_ao(int gw, int gh, const float *h, float heightScale, float strength, float *out);
/// 出力は RGBX（メモリ順 R,G,B,X）、行 y0..y1-1
void fc_hf_render_rows(const fc_hf_params *p, int W, int H, int y0, int y1, uint32_t *out);
/// 正規化画面座標(u,v)のレイが当たる点までの距離（外れは -1）
/// カメラが地形の中に入っていたら、地面のすぐ上まで持ち上げる（中に入ると画面が一色になってしまう）。
/// p の gw・gh・heightScale・camPos を決めてから呼ぶ
void fc_hf_lift_camera(fc_hf_params *p, const float *height);
float fc_hf_pick(const fc_hf_params *p, int W, int H, float u, float v);
/// いまのカメラで、細かく計算し直す値打ちのある範囲を決める。要らなければ 0。
/// done の範囲はもう細かいものとして、残り（奥のほう）から次の範囲を決める
int fc_hf_plan_window(const fc_hf_params *p, int W, int H, float detail, double maxCells, int maxSide,
                      const fc_hf_window *done, int ndone, fc_hf_window *out);
/// 細かい地形の縁をその下の地形になじませ、谷の暗さを求める（p に奥の細かい地形が入っていれば、それも下とみなす）
void fc_hf_finish_window(const fc_hf_params *p, const fc_hf_window *w, float aoStrength, float *height, float *color, float *ao);

/// まわりの地形 k 枚目（0 が内側）の大きさと置き場所。全体の地形の点の数から決める
void fc_hf_outer_layout(int gw, int gh, double maxCells, int k, fc_hf_layer *out);
/// まわりの地形 k 枚目の縁を、内と外の地形になじませ、谷の暗さを求める。外側の 1 枚から順に呼ぶ
void fc_hf_finish_outer(const fc_hf_params *p, int k, float aoStrength, float *height, float *color, float *ao);

// ============ 自然物フラクタル ============

/// engine 名と mode、パラメータ（キー/値）、パレット（RGB 0..1 の並び）で描画。成功で 1
int fc_nature_render(const char *engine, int mode, int nvals, const char *const *keys, const double *vals,
                     int npal, const float *palette, int width, int height,
                     uint32_t *out, const volatile int *cancel);

/// 並列実行に使うスレッド数（0 なら自動）
void fc_set_threads(int n);

// ---------- ブッダブロ（Buddhabrot） ----------
typedef struct {
    int width, height;
    double cx, cy, scale;     // 表示範囲（scale は横幅）
    int layers;               // 1 または 3（ネビュラブロ）
    int maxIter[3], minIter[3];
    int anti;                 // 1: 発散しない軌道を描く（アンチブッダブロ）
    int sampling;             // 0 自動, 1 一様, 2 メトロポリス・ヘイスティングス
    double bailout;
    double sampleRadius;      // 一様サンプリングの範囲（原点中心の正方形の半幅）
    int julia;
    double cRe, cIm;
} fc_bb_params;

typedef struct {
    float color[3][3];        // 各層の色（線形 0..1）
    float exposure;           // 明るさ
    float gamma;              // 0.2..1
    float blackPoint;         // 0..3 薄いもやを消す強さ
    float bg[3];
    const uint32_t *lut;      // グラデーション（NULL なら color で塗る）。単層では濃さをそのまま色に、
                              // 3 層では濃さと層の割合から色あいだけを取り、明るさは濃さで決める
    int lutN;
} fc_bb_look;

typedef struct fc_bb fc_bb;
fc_bb *fc_bb_create(const fc_formula *f, const fc_bb_params *p, unsigned seed);
/// 標本を追加（並列）。cancel が非 0 になると途中で戻る
void fc_bb_run(fc_bb *bb, long long samples, const volatile int *cancel);
long long fc_bb_samples(const fc_bb *bb);
int fc_bb_method(const fc_bb *bb);   // 1 一様, 2 メトロポリス
void fc_bb_render(const fc_bb *bb, const fc_bb_look *look, uint32_t *out);
void fc_bb_free(fc_bb *bb);

#ifdef __cplusplus
}
#endif
#endif
