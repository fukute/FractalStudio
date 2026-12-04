#ifndef NATURE_H
#define NATURE_H
#include "fc_util.h"
int nature_terrain3d(const fc_nctx *c, uint32_t *out);
int nature_heightmap(const fc_nctx *c, uint32_t *out);
int nature_ridges(const fc_nctx *c, uint32_t *out);
int nature_clouds(const fc_nctx *c, uint32_t *out);
int nature_tree(const fc_nctx *c, uint32_t *out);
int nature_lsystem(const fc_nctx *c, uint32_t *out);
int nature_ifs(const fc_nctx *c, uint32_t *out);
int nature_phyllotaxis(const fc_nctx *c, uint32_t *out);
int nature_branching(const fc_nctx *c, uint32_t *out);
int nature_snowflake(const fc_nctx *c, uint32_t *out);
int nature_texture(const fc_nctx *c, uint32_t *out);
int nature_voronoi(const fc_nctx *c, uint32_t *out);
int nature_spiral(const fc_nctx *c, uint32_t *out);
int nature_planet(const fc_nctx *c, uint32_t *out);
int nature_nebula(const fc_nctx *c, uint32_t *out);
#endif
