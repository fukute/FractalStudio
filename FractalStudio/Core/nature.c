// 自然物フラクタルのディスパッチ
#include "fcore.h"
#include "nature.h"

int fc_nature_render(const char *engine, int mode, int nvals, const char *const *keys, const double *vals,
                     int npal, const float *palette, int width, int height,
                     uint32_t *out, const volatile int *cancel) {
    if (!engine || width <= 0 || height <= 0 || !out) return 0;
    fc_nctx c;
    c.n = nvals; c.keys = keys; c.vals = vals;
    c.npal = npal; c.pal = palette;
    c.mode = mode; c.w = width; c.h = height; c.cancel = cancel;
    c.seed = (uint32_t)P(&c, "seed", 1);
    c.f1 = P(&c, "oneOverF", 1) > 0.5;
    c.fluct = (float)P(&c, "fluctuation", 0.5);
    c.colorVar = (float)P(&c, "colorVariety", 0.5);
    int extra = (int)P(&c, "extraColors", 0);
    c.npalBase = (extra > 0 && extra < npal) ? npal - extra : npal;
    static const struct { const char *name; int (*fn)(const fc_nctx *, uint32_t *); } T[] = {
        {"terrain3D", nature_terrain3d}, {"heightMap", nature_heightmap}, {"ridges", nature_ridges},
        {"clouds", nature_clouds}, {"tree", nature_tree}, {"lsystem", nature_lsystem}, {"ifs", nature_ifs},
        {"phyllotaxis", nature_phyllotaxis}, {"branching", nature_branching}, {"snowflake", nature_snowflake},
        {"texture", nature_texture}, {"voronoi", nature_voronoi}, {"spiral", nature_spiral}, {"planet", nature_planet}, {"nebula", nature_nebula},
    };
    for (size_t i = 0; i < sizeof T / sizeof T[0]; i++)
        if (strcmp(engine, T[i].name) == 0) {
            // 1/f ゆらぎ：ノイズを使う種類（地形・雲・素材・惑星・星雲など）では粗さそのものをゆらがせる
            fc_g_fluct = c.f1 ? c.fluct : 0.f;
            fc_stop_flag = cancel;
            int ok = T[i].fn(&c, out);
            fc_g_fluct = 0;
            if (ok && !CANCELLED(&c)) {
                // 規則的な図形で作る種類（シダ・花・結晶・模様・貝など）は、仕上げに形をわずかにゆがめる
                static const char *const W1[] = {"ifs", "phyllotaxis", "snowflake", "voronoi", "spiral"};
                if (c.f1) for (size_t q = 0; q < sizeof W1 / sizeof W1[0]; q++)
                    if (strcmp(engine, W1[q]) == 0) organic_warp(&c, out, 0.012f * c.fluct * (strcmp(engine, "snowflake") == 0 ? 0.5f : 1.f));
                static const char *const SK[] = {"tree", "lsystem", "terrain3D", "ridges", "clouds", "branching", "snowflake"};
                int sky = 0;
                for (size_t q = 0; q < sizeof SK / sizeof SK[0]; q++) if (strcmp(engine, SK[q]) == 0) sky = 1;
                color_enrich(&c, out, sky);
                // 写真のような仕上げ：コントラスト（S字）と彩度を少し上げる
                float vivid = (float)P(&c, "vivid", 0.5);
                if (vivid > 0.001f) {
                    size_t n = (size_t)width * height;
                    float ks = 1.f + 0.45f * vivid, kc = 0.5f * vivid;
                    for (size_t q = 0; q < n; q++) {
                        uint32_t px = out[q];
                        float ch[3] = {(px & 255) / 255.f, ((px >> 8) & 255) / 255.f, ((px >> 16) & 255) / 255.f};
                        float l = 0.299f * ch[0] + 0.587f * ch[1] + 0.114f * ch[2];
                        for (int k = 0; k < 3; k++) {
                            float v = l + (ch[k] - l) * ks;                       // 彩度
                            float sc = v * v * (3.f - 2.f * v);                    // S字
                            v = v + (sc - v) * kc;
                            ch[k] = v < 0 ? 0 : v > 1 ? 1 : v;
                        }
                        out[q] = (uint32_t)(ch[0] * 255.f + 0.5f) | ((uint32_t)(ch[1] * 255.f + 0.5f) << 8) | ((uint32_t)(ch[2] * 255.f + 0.5f) << 16) | 0xFF000000u;
                    }
                }
            }
            fc_stop_flag = NULL;
            return ok;
        }
    return 0;
}
