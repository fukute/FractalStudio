// C ビルドと C++ ビルドで計算結果が一致するかを確かめる。
// 同じソースを -x c と -x c++ でビルドし、出てきた数値のハッシュを比べる。
#include "fcore.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static unsigned long long h64(const void *p, size_t n) {
    const unsigned char *b = (const unsigned char *)p;
    unsigned long long h = 1469598103934665603ULL;
    for (size_t i = 0; i < n; i++) { h ^= b[i]; h *= 1099511628211ULL; }
    return h;
}

static void fractal_case(const char *expr, const char *z0, const char *cx, const char *cy,
                         double scale, int prec, int stat) {
    char err[256] = {0};
    fc_formula *f = fc_formula_compile(expr, z0, err, sizeof err);
    if (!f) { printf("compile failed: %s\n", err); exit(1); }
    fc_params p;
    memset(&p, 0, sizeof p);
    p.bailout = 1000; p.epsilon = 1e-10; p.maxIter = 400;
    p.precision = prec; p.periodicity = 1; p.orbitStat = stat;
    p.trapR = 0.5; p.stripe = 5;
    const int W = 96, H = 72;
    fc_job *j = fc_job_create(f, &p, cx, cy, scale, W, H, NULL);
    if (!j) { printf("job failed\n"); exit(1); }
    float *v = (float *)malloc(sizeof(float) * W * H);
    float *a = (float *)malloc(sizeof(float) * W * H);
    float *ft = (float *)malloc(sizeof(float) * W * H);
    for (int y = 0; y < H; y++) fc_job_row2(j, y, v + y * W, a + y * W, stat ? ft + y * W : NULL);
    printf("%-26s m=%d d=%-4d v=%016llx a=%016llx f=%016llx\n", expr,
           fc_job_method(j), fc_job_digits(j),
           h64(v, sizeof(float) * W * H), h64(a, sizeof(float) * W * H),
           stat ? h64(ft, sizeof(float) * W * H) : 0ULL);
    free(v); free(a); free(ft);
    fc_job_free(j);
    fc_formula_free(f);
}

static void nature_case(const char *engine, int mode) {
    const int W = 128, H = 96;
    uint32_t *out = (uint32_t *)malloc(sizeof(uint32_t) * W * H);
    float pal[21];
    for (int i = 0; i < 21; i++) pal[i] = (float)((i * 37) % 100) / 100.f;
    const char *keys[1] = {"seed"};
    double vals[1] = {7};
    int ok = fc_nature_render(engine, mode, 1, keys, vals, 7, pal, W, H, out, NULL);
    printf("%-26s mode=%d ok=%d px=%016llx\n", engine, mode, ok,
           h64(out, sizeof(uint32_t) * W * H));
    free(out);
}

static void hf_case(void) {
    const int G = 64, W = 96, H = 72;
    float *hgt = (float *)malloc(sizeof(float) * G * G);
    float *col = (float *)malloc(sizeof(float) * G * G * 3);
    for (int i = 0; i < G * G; i++) {
        float x = (float)(i % G) / G, y = (float)(i / G) / G;
        hgt[i] = 0.5f + 0.5f * (float)(x * y - 0.25);
        col[i * 3 + 0] = x; col[i * 3 + 1] = y; col[i * 3 + 2] = 0.5f;
    }
    fc_hf_params p;
    memset(&p, 0, sizeof p);
    p.gw = G; p.gh = G; p.height = hgt; p.color = col;
    p.heightScale = 0.4f; p.tanHalf = 0.5f;
    p.camPos[0] = 0; p.camPos[1] = 1.2f; p.camPos[2] = 2.5f;
    p.camFwd[2] = -1; p.camRight[0] = 1; p.camUp[1] = 1;
    p.light[0] = 0.5f; p.light[1] = 0.7f; p.light[2] = 0.5f;
    p.sunColor[0] = p.sunColor[1] = p.sunColor[2] = 1;
    p.ambient = 0.3f; p.diffuse = 0.9f; p.specular = 0.3f; p.shininess = 30;
    p.shadows = 1; p.shadowFill = 0.15f; p.supersample = 1;
    p.blockSize = 8;
    int nb = fc_hf_block_count(G, G, p.blockSize);
    float *bm = (float *)malloc(sizeof(float) * (size_t)(nb > 0 ? nb : 1));
    fc_hf_build_blocks(G, G, hgt, p.blockSize, bm);
    p.blockMax = bm;
    p.normalEps = 0.75f;
    p.bgTop[2] = 0.3f; p.bgBottom[2] = 0.1f;
    uint32_t *out = (uint32_t *)malloc(sizeof(uint32_t) * W * H);
    fc_hf_render_rows(&p, W, H, 0, H, out);
    printf("%-26s px=%016llx\n", "heightfield", h64(out, sizeof(uint32_t) * W * H));
    free(out); free(hgt); free(col); free(bm);
}

int main(void) {
    fc_set_threads(1);          // 並列の実行順に左右されないようにする
    fractal_case("z^2 + c", "0", "-0.6", "0", 3.6, 1, 0);
    fractal_case("z^2 + c", "0", "-0.743643887037151", "0.131825904205330", 1e-9, 2, 0);
    fractal_case("z^2 + c", "0", "-1.7492046334590113", "0.0000000000000000", 1e-20, 3, 0);
    fractal_case("fold(z)^2 + conj(c)", "0", "-0.45", "0.5", 3.6, 1, 0);
    fractal_case("z - (z^3 - 1)/(3z^2)", "0", "0", "0", 3.2, 1, 0);
    fractal_case("sin(z)*c", "c", "0", "0", 8, 1, 5);
    fractal_case("exp(z) + c", "0", "-1.5", "0", 6, 1, 6);
    fractal_case("z^3 + c", "0", "0", "0", 3.2, 1, 11);
    nature_case("terrain3D", 1);
    nature_case("terrain3D", 5);
    nature_case("ridges", 0);
    nature_case("clouds", 0);
    nature_case("tree", 0);
    nature_case("lsystem", 0);
    nature_case("ifs", 0);
    nature_case("phyllotaxis", 0);
    nature_case("branching", 0);
    nature_case("snowflake", 0);
    nature_case("texture", 0);
    nature_case("voronoi", 0);
    nature_case("spiral", 0);
    nature_case("planet", 0);
    nature_case("nebula", 0);
    nature_case("heightMap", 0);
    hf_case();
    return 0;
}
