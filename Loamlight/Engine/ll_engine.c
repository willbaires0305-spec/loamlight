#include "ll_engine.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>

struct LLWorld {
    int kind, sx, sy, sz, cx, cz;
    uint32_t seed, rng;
    uint8_t *cells;
    int16_t *tops;
    uint8_t *dirty;
    float sun, time;
    bool free_build;
    int counts[LL_BLOCK_COUNT];
    int pick, hearts;
    float regen, spawn;
    int next_uid;
    LLCreature mobs[LL_MAX_CREATURES];
};

static const char *NAMES[LL_BLOCK_COUNT] = {
    "Air", "Loam", "Fernmat", "Slate", "Dune", "Coilwood", "Frond", "Coilboard",
    "Glowcap", "Tideglass", "Ember Seam", "Lumen Vein", "Hearthbrick", "Mere",
    "Rootstone", "Cloudwool"
};
static const float DIG[LL_BLOCK_COUNT] = {
    0, .5f, .55f, 1.4f, .45f, 1.f, .25f, .9f, .3f, .4f, 1.8f, 2.4f, 1.6f, -1, -1, .3f
};
static const LLRecipe RECIPES[] = {
    { "Coilboard x4",   LL_COILBOARD, 4, { LL_COILWOOD, 0, 0 },            { 1, 0, 0 } },
    { "Slate Pick",     0, 1,            { LL_COILBOARD, LL_LOAM, 0 },     { 4, 2, 0 } },
    { "Ember Pick",     0, 2,            { LL_COILBOARD, LL_SLATE, LL_EMBER }, { 2, 6, 3 } },
    { "Glowcap x3",     LL_GLOWCAP, 3,   { LL_EMBER, LL_COILBOARD, 0 },    { 1, 1, 0 } },
    { "Hearthbrick x4", LL_BRICK, 4,     { LL_SLATE, LL_LOAM, 0 },         { 2, 2, 0 } },
    { "Tideglass x2",   LL_TIDEGLASS, 2, { LL_DUNE, 0, 0 },                { 2, 0, 0 } },
    { "Cloudwool x4",   LL_CLOUD, 4,     { LL_FROND, LL_LUMEN, 0 },        { 4, 1, 0 } },
};

const char *ll_block_name(int b) { return b >= 0 && b < LL_BLOCK_COUNT ? NAMES[b] : "?"; }
bool ll_solid(int b) { return b != LL_AIR && b != LL_MERE; }
static bool opaque(int b) { return b != LL_AIR && b != LL_MERE && b != LL_TIDEGLASS; }

// ---------- noise ----------
static uint32_t hash3(uint32_t s, int x, int y, int z) {
    uint32_t h = s ^ (uint32_t)x * 374761393u ^ (uint32_t)y * 668265263u ^ (uint32_t)z * 2147483647u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h = (h ^ (h >> 15)) * 2246822519u;
    return h ^ (h >> 16);
}
static float rnd3(uint32_t s, int x, int y, int z) { return (hash3(s, x, y, z) >> 8) / 16777216.f; }
static float smooth(float t) { return t * t * (3 - 2 * t); }
static float lerp(float a, float b, float t) { return a + (b - a) * t; }
static float noise3(uint32_t s, float x, float y, float z) {
    int ix = (int)floorf(x), iy = (int)floorf(y), iz = (int)floorf(z);
    float u = smooth(x - ix), v = smooth(y - iy), t = smooth(z - iz), c[2];
    for (int k = 0; k < 2; k++) {
        float a = lerp(rnd3(s, ix, iy, iz + k), rnd3(s, ix + 1, iy, iz + k), u);
        float b = lerp(rnd3(s, ix, iy + 1, iz + k), rnd3(s, ix + 1, iy + 1, iz + k), u);
        c[k] = lerp(a, b, v);
    }
    return lerp(c[0], c[1], t);
}
static float fbm(uint32_t s, float x, float z) {
    return noise3(s, x, 0, z) * .55f + noise3(s + 1, x * 2.1f, 0, z * 2.1f) * .3f
         + noise3(s + 2, x * 4.3f, 0, z * 4.3f) * .15f;
}
static float frand(LLWorld *w) {
    w->rng ^= w->rng << 13; w->rng ^= w->rng >> 17; w->rng ^= w->rng << 5;
    return (w->rng >> 8) / 16777216.f;
}

// ---------- cells ----------
static inline bool inside(const LLWorld *w, int x, int y, int z) {
    return x >= 0 && y >= 0 && z >= 0 && x < w->sx && y < w->sy && z < w->sz;
}
static inline size_t at(const LLWorld *w, int x, int y, int z) {
    return ((size_t)y * w->sz + z) * w->sx + x;
}
int ll_get(const LLWorld *w, int x, int y, int z) { return inside(w, x, y, z) ? w->cells[at(w, x, y, z)] : LL_AIR; }
static void put(LLWorld *w, int x, int y, int z, int b) { if (inside(w, x, y, z)) w->cells[at(w, x, y, z)] = (uint8_t)b; }
static void retop(LLWorld *w, int x, int z) {
    int y = w->sy;
    while (y > 0 && !opaque(w->cells[at(w, x, y - 1, z)])) y--;
    w->tops[z * w->sx + x] = (int16_t)y;
}
int ll_top(const LLWorld *w, int x, int z) {
    int y = w->sy;
    if (x < 0 || z < 0 || x >= w->sx || z >= w->sz) return 0;
    while (y > 0 && !ll_solid(w->cells[at(w, x, y - 1, z)])) y--;
    return y;
}
static void dirty_box(LLWorld *w, int x, int z, int r) {
    for (int c = (z - r < 0 ? 0 : z - r) / LL_CHUNK; c <= (z + r) / LL_CHUNK && c < w->cz; c++)
        for (int a = (x - r < 0 ? 0 : x - r) / LL_CHUNK; a <= (x + r) / LL_CHUNK && a < w->cx; a++)
            w->dirty[c * w->cx + a] = 1;
}
bool ll_set(LLWorld *w, int x, int y, int z, int b) {
    if (!inside(w, x, y, z) || b < 0 || b >= LL_BLOCK_COUNT) return false;
    int old = w->cells[at(w, x, y, z)];
    if (old == b) return false;
    w->cells[at(w, x, y, z)] = (uint8_t)b;
    retop(w, x, z);
    dirty_box(w, x, z, (old == LL_GLOWCAP || b == LL_GLOWCAP) ? 8 : 2);
    return true;
}
int ll_block_total(const LLWorld *w) {
    int n = 0;
    for (size_t i = 0, e = (size_t)w->sx * w->sy * w->sz; i < e; i++) n += w->cells[i] != 0;
    return n;
}

// ---------- generation ----------
static void umbrella_tree(LLWorld *w, int x, int y, int z, uint32_t h) {
    int tall = 4 + h % 3, r = 2 + (h >> 4) % 2;
    for (int i = 0; i < tall; i++) put(w, x, y + i, z, LL_COILWOOD);
    for (int dx = -r; dx <= r; dx++) for (int dz = -r; dz <= r; dz++) {
        int d2 = dx * dx + dz * dz;
        if (d2 > r * r + 1) continue;
        if (ll_get(w, x + dx, y + tall, z + dz) == LL_AIR) put(w, x + dx, y + tall, z + dz, LL_FROND);
        if (d2 <= (r - 1) * (r - 1)) put(w, x + dx, y + tall + 1, z + dz, LL_FROND);
        // drooping fringe
        if (d2 >= r * r - 1 && (rnd3(h, dx, 1, dz) < .55f)) {
            int drop = 1 + (int)(rnd3(h, dx, 2, dz) * 2);
            for (int k = 1; k <= drop; k++)
                if (ll_get(w, x + dx, y + tall - k, z + dz) == LL_AIR) put(w, x + dx, y + tall - k, z + dz, LL_FROND);
        }
    }
}
static void generate(LLWorld *w) {
    uint32_t s = w->seed * 7919u + 17;
    if (w->kind == LL_KIND_ROOM) return;
    bool isl = w->kind == LL_KIND_ISLAND;
    int sea = isl ? 0 : 13;
    float cx = w->sx / 2.f, cz = w->sz / 2.f;
    for (int z = 0; z < w->sz; z++) for (int x = 0; x < w->sx; x++) {
        int top, bottom = 0;
        if (isl) {
            float dx = (x + .5f - cx) / cx, dz = (z + .5f - cz) / cz;
            float edge = 1 - sqrtf(dx * dx + dz * dz) / (.8f + .25f * fbm(s + 9, x * .15f, z * .15f));
            if (edge <= 0) continue;
            float f = fbm(s, x * .09f, z * .09f);
            top = 9 + (int)(f * 7 * smooth(fminf(1, edge * 2.5f)));
            bottom = 9 - (int)(9.f * sqrtf(fminf(1, edge)) * (.75f + .4f * noise3(s + 5, x * .3f, 0, z * .3f)));
            if (bottom < 0) bottom = 0;
        } else {
            float f = fbm(s, x * .022f, z * .022f);
            float mesa = noise3(s + 21, x * .035f, 0, z * .035f);
            float lift = smooth(fminf(1, fmaxf(0, (mesa - .58f) * 9)));   // steep-sided tablelands
            top = 6 + (int)(f * 17 + lift * (6 + 5 * noise3(s + 22, x * .02f, 0, z * .02f)));
        }
        if (top > w->sy - 10) top = w->sy - 10;
        for (int y = bottom; y < top; y++) {
            int depth = top - 1 - y, b;
            bool beach = !isl && top <= sea + 1;
            if (depth == 0) b = beach ? LL_DUNE : LL_TURF;
            else if (depth < 3) b = beach ? LL_DUNE : LL_LOAM;
            else {
                b = LL_SLATE;
                float r = rnd3(s + 40, x, y, z);
                if (noise3(s + 41, x * .28f, y * .28f, z * .28f) > .74f && r < .7f) b = LL_EMBER;
                else if (y < (isl ? 6 : 10) && noise3(s + 42, x * .3f, y * .3f, z * .3f) > .77f && r < .7f) b = LL_LUMEN;
            }
            if (!isl && y == 0) b = LL_ROOTSTONE;
            else if (!isl && depth > 0 && top > sea + 1) {   // winding caves, some open to the air
                float a = noise3(s + 50, x * .075f, y * .11f, z * .075f) - .5f;
                float c = noise3(s + 51, x * .075f, y * .11f, z * .075f) - .5f;
                if (a * a + c * c < .0032f) b = LL_AIR;
            }
            put(w, x, y, z, b);
        }
        for (int y = top; y < sea; y++) put(w, x, y, z, LL_MERE);
    }
    int gap = isl ? 6 : 8;
    for (int gz = 0; gz < w->sz / gap; gz++) for (int gx = 0; gx < w->sx / gap; gx++) {
        uint32_t h = hash3(s + 60, gx, 0, gz);
        int x = gx * gap + 1 + (h >> 3) % (gap - 2), z = gz * gap + 1 + (h >> 9) % (gap - 2);
        int y = ll_top(w, x, z);
        if (y < 1 || ll_get(w, x, y - 1, z) != LL_TURF) continue;
        if (abs(x - w->sx / 2) < 3 && abs(z - w->sz / 2) < 3) continue;
        int roll = (h >> 16) % 100;
        if (roll < 42) umbrella_tree(w, x, y, z, h);
        else if (roll < 50) { put(w, x, y, z, LL_COILWOOD); put(w, x, y + 1, z, LL_GLOWCAP); }
    }
}
static LLWorld *alloc_world(int kind, uint32_t seed) {
    if (kind < 0 || kind > 2) return NULL;
    static const int DIM[3][3] = { { 64, 16, 64 }, { 32, 32, 32 }, { 128, 48, 128 } };
    LLWorld *w = calloc(1, sizeof *w);
    if (!w) return NULL;
    w->kind = kind; w->seed = seed; w->rng = seed * 2654435761u | 1;
    w->sx = DIM[kind][0]; w->sy = DIM[kind][1]; w->sz = DIM[kind][2];
    w->cx = w->sx / LL_CHUNK; w->cz = w->sz / LL_CHUNK;
    w->cells = calloc((size_t)w->sx * w->sy * w->sz, 1);
    w->tops = calloc((size_t)w->sx * w->sz, sizeof(int16_t));
    w->dirty = malloc((size_t)w->cx * w->cz);
    if (!w->cells || !w->tops || !w->dirty) { ll_destroy(w); return NULL; }
    memset(w->dirty, 1, (size_t)w->cx * w->cz);
    w->sun = 1; w->time = .12f; w->hearts = 10; w->next_uid = 1; w->spawn = 3;
    return w;
}
static void retop_all(LLWorld *w) { for (int z = 0; z < w->sz; z++) for (int x = 0; x < w->sx; x++) retop(w, x, z); }
LLWorld *ll_create(int kind, uint32_t seed) {
    LLWorld *w = alloc_world(kind, seed);
    if (w) { generate(w); retop_all(w); }
    return w;
}
void ll_destroy(LLWorld *w) { if (w) { free(w->cells); free(w->tops); free(w->dirty); free(w); } }
int ll_kind(const LLWorld *w) { return w->kind; }
void ll_size(const LLWorld *w, int *x, int *y, int *z) { *x = w->sx; *y = w->sy; *z = w->sz; }
void ll_spawn_point(const LLWorld *w, float *px, float *py, float *pz) {
    int cx = w->sx / 2, cz = w->sz / 2;
    for (int r = 0; r < w->sx / 2; r++)
        for (int dz = -r; dz <= r; dz++) for (int dx = -r; dx <= r; dx++) {
            if (abs(dx) != r && abs(dz) != r) continue;
            int x = cx + dx, z = cz + dz, y = ll_top(w, x, z);
            int under = ll_get(w, x, y - 1, z);
            if (w->kind != LL_KIND_ROOM && (y < 1 || under == LL_FROND || ll_get(w, x, y, z) == LL_MERE)) continue;
            *px = x + .5f; *py = (float)y; *pz = z + .5f;
            return;
        }
    *px = cx + .5f; *py = (float)ll_top(w, cx, cz); *pz = cz + .5f;
}

// ---------- light and mesh ----------
int ll_chunk_count(const LLWorld *w) { return w->cx * w->cz; }
int ll_next_dirty(LLWorld *w) {
    for (int i = 0; i < w->cx * w->cz; i++) if (w->dirty[i]) { w->dirty[i] = 0; return i; }
    return -1;
}
void ll_mark_all_dirty(LLWorld *w) { memset(w->dirty, 1, (size_t)w->cx * w->cz); }
void ll_set_sun(LLWorld *w, float sun) {
    float q = roundf(sun * 5) / 5;
    if (q == w->sun) return;
    w->sun = q;
    for (int y = 0; y < w->sy; y++) for (int z = 0; z < w->sz; z++) for (int x = 0; x < w->sx; x++)
        if (w->cells[at(w, x, y, z)] == LL_GLOWCAP) dirty_box(w, x, z, 8);
}
static float sky_light(const LLWorld *w, int x, int y, int z) {
    int open = 0;
    for (int dz = -2; dz <= 2; dz++) for (int dx = -2; dx <= 2; dx++) {
        int a = x + dx, c = z + dz;
        open += (a < 0 || c < 0 || a >= w->sx || c >= w->sz) ? 1 : y >= w->tops[c * w->sx + a];
    }
    bool direct = x < 0 || z < 0 || x >= w->sx || z >= w->sz || y >= w->tops[z * w->sx + x];
    return (direct ? .55f : .16f) + .45f * open / 25.f;
}
typedef struct { int x, y, z; } Lamp;
typedef struct { LLPart *p; int vcap, icap; } Builder;

static const int DIRS[6][3] = { {1,0,0}, {-1,0,0}, {0,1,0}, {0,-1,0}, {0,0,1}, {0,0,-1} };
static const float SHADE[6] = { .8f, .8f, 1.f, .55f, .68f, .68f };
// Corner order is counter-clockwise seen from outside; s,t run right and up the face.
static const float CORNER[6][4][3] = {
    { {1,0,1}, {1,0,0}, {1,1,0}, {1,1,1} }, { {0,0,0}, {0,0,1}, {0,1,1}, {0,1,0} },
    { {0,1,1}, {1,1,1}, {1,1,0}, {0,1,0} }, { {0,0,0}, {1,0,0}, {1,0,1}, {0,0,1} },
    { {0,0,1}, {1,0,1}, {1,1,1}, {0,1,1} }, { {1,0,0}, {0,0,0}, {0,1,0}, {1,1,0} },
};
// Tile slots: two rows of 16. Turf uses three (top, side, bottom); coilwood two.
static int tile_slot(int b, int face) {
    if (b == LL_TURF) return face == 2 ? LL_TURF : face == 3 ? LL_LOAM : 16;
    if (b == LL_COILWOOD) return (face == 2 || face == 3) ? 17 : LL_COILWOOD;
    if (b == LL_GLOWCAP) return face == 2 ? 18 : LL_GLOWCAP;
    return b;
}
void ll_tile_origin(int b, int face, int shade, int *px, int *py) {
    int s = tile_slot(b, face);
    *px = (s % 16) * LL_TILE; *py = (shade * 2 + s / 16) * LL_TILE;
}
static void quad(Builder *b, int x, int y, int z, int f, int block, float light) {
    LLPart *p = b->p;
    if (p->vertex_count + 4 > b->vcap) {
        b->vcap = b->vcap ? b->vcap * 2 : 256; b->icap = b->vcap / 4 * 6;
        p->positions = realloc(p->positions, sizeof(float) * 3 * b->vcap);
        p->normals = realloc(p->normals, sizeof(float) * 3 * b->vcap);
        p->uvs = realloc(p->uvs, sizeof(float) * 2 * b->vcap);
        p->indices = realloc(p->indices, sizeof(uint32_t) * b->icap);
    }
    int shade = (int)lroundf(light * 7);
    shade = shade < 0 ? 0 : shade > 7 ? 7 : shade;
    int px, py;
    ll_tile_origin(block, f, shade, &px, &py);
    static const float ST[4][2] = { {0,0}, {1,0}, {1,1}, {0,1} };
    const float pad = 1.5f;
    for (int i = 0; i < 4; i++) {
        int v = p->vertex_count + i;
        float cy = CORNER[f][i][1];
        if (block == LL_MERE && cy > 0) cy = .86f;
        p->positions[v * 3] = x + CORNER[f][i][0]; p->positions[v * 3 + 1] = y + cy; p->positions[v * 3 + 2] = z + CORNER[f][i][2];
        for (int k = 0; k < 3; k++) p->normals[v * 3 + k] = (float)DIRS[f][k];
        p->uvs[v * 2] = (px + pad + ST[i][0] * (LL_TILE - 2 * pad)) / LL_ATLAS;
        p->uvs[v * 2 + 1] = 1 - (py + pad + (1 - ST[i][1]) * (LL_TILE - 2 * pad)) / LL_ATLAS;
    }
    static const int ORDER[6] = { 0, 1, 2, 0, 2, 3 };
    for (int i = 0; i < 6; i++) p->indices[p->index_count++] = (uint32_t)(p->vertex_count + ORDER[i]);
    p->vertex_count += 4;
}
void ll_mesh(const LLWorld *w, int chunk, LLMesh *out) {
    memset(out, 0, sizeof *out);
    int x0 = chunk % w->cx * LL_CHUNK, z0 = chunk / w->cx * LL_CHUNK;
    Lamp lamps[128]; int n = 0;
    for (int y = 0; y < w->sy; y++) for (int z = z0 - 8; z < z0 + LL_CHUNK + 8; z++) for (int x = x0 - 8; x < x0 + LL_CHUNK + 8; x++)
        if (n < 128 && ll_get(w, x, y, z) == LL_GLOWCAP) lamps[n++] = (Lamp){ x, y, z };
    Builder b[LL_PART_COUNT] = { { 0 } };
    for (int i = 0; i < LL_PART_COUNT; i++) b[i].p = &out->parts[i];
    for (int y = 0; y < w->sy; y++) for (int z = z0; z < z0 + LL_CHUNK; z++) for (int x = x0; x < x0 + LL_CHUNK; x++) {
        int c = w->cells[at(w, x, y, z)];
        if (!c) continue;
        for (int f = 0; f < 6; f++) {
            int a = x + DIRS[f][0], h = y + DIRS[f][1], d = z + DIRS[f][2], o = ll_get(w, a, h, d);
            if (opaque(o) || o == c) continue;
            if (c == LL_MERE && f != 2) continue;             // only the water's surface is drawn
            if (w->kind == LL_KIND_LAND && y == 0 && f == 3) continue;
            float sky = sky_light(w, a, h, d) * SHADE[f], lamp = 0;
            for (int i = 0; i < n; i++) {
                float dx = lamps[i].x - a, dy = lamps[i].y - h, dz = lamps[i].z - d;
                float l = 1.05f - sqrtf(dx * dx + dy * dy + dz * dz) / 8;
                if (l > lamp) lamp = l;
            }
            lamp *= .7f + .3f * SHADE[f];
            if (c == LL_GLOWCAP) quad(&b[LL_PART_LAMP], x, y, z, f, c, 1);
            else if (c == LL_TIDEGLASS) quad(&b[LL_PART_GLASS], x, y, z, f, c, fmaxf(sky, .6f));
            else if (c == LL_MERE) quad(&b[LL_PART_WATER], x, y, z, f, c, fmaxf(sky, .5f));
            else if (lamp > sky * w->sun) quad(&b[LL_PART_LAMP], x, y, z, f, c, lamp);
            else quad(&b[LL_PART_SUN], x, y, z, f, c, sky);
        }
    }
}
void ll_mesh_free(LLMesh *m) {
    for (int i = 0; i < LL_PART_COUNT; i++) {
        free(m->parts[i].positions); free(m->parts[i].normals); free(m->parts[i].uvs); free(m->parts[i].indices);
    }
    memset(m, 0, sizeof *m);
}
bool ll_resolve_hit(const LLWorld *w, float x, float y, float z, int block[3], int place[3]) {
    float p[3] = { x, y, z }, off[3];
    int axis[3] = { 0, 1, 2 };
    for (int i = 0; i < 3; i++) off[i] = fabsf(p[i] - roundf(p[i]));
    for (int i = 0; i < 2; i++) for (int j = 0; j < 2 - i; j++)
        if (off[axis[j]] > off[axis[j + 1]]) { int t = axis[j]; axis[j] = axis[j + 1]; axis[j + 1] = t; }
    for (int i = 0; i < 3; i++) {
        int k = axis[i], a[3], b[3];
        for (int j = 0; j < 3; j++) a[j] = b[j] = (int)floorf(p[j]);
        b[k] = (int)roundf(p[k]); a[k] = b[k] - 1;
        bool sa = ll_solid(ll_get(w, a[0], a[1], a[2])), sb = ll_solid(ll_get(w, b[0], b[1], b[2]));
        if (sa == sb) continue;
        memcpy(block, sa ? a : b, sizeof a); memcpy(place, sa ? b : a, sizeof a);
        return true;
    }
    return false;
}

// ---------- block art ----------
typedef struct { float r, g, b; } RGB;
static RGB hex(uint32_t h) { return (RGB){ (h >> 16 & 255) / 255.f, (h >> 8 & 255) / 255.f, (h & 255) / 255.f }; }
static RGB mix(RGB a, RGB b, float t) {
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    return (RGB){ lerp(a.r, b.r, t), lerp(a.g, b.g, t), lerp(a.b, b.b, t) };
}
static float band(float v, float c, float half, float soft) { return 1 - smooth(fminf(1, fmaxf(0, (fabsf(v - c) - half) / soft))); }
static RGB paint(int slot, float u, float v, float *alpha) {   // v = 0 at the top of the tile
    float n = noise3(900 + slot, u * 5, v * 5, 0), fine = noise3(930 + slot, u * 15, v * 15, 0);
    float cu = u - .5f, cv = v - .5f, r = sqrtf(cu * cu + cv * cv);
    RGB c;
    *alpha = 1;
    switch (slot) {
    case LL_LOAM: {
        c = mix(hex(0x5b3350), hex(0x7a4763), n);
        c = mix(c, hex(0xa5677c), band(sinf((v * 3 + n * .5f) * 6.283f), 1, .02f, .25f) * .5f);
        break; }
    case LL_TURF: {
        c = mix(hex(0x1f9a8a), hex(0x54cda6), n * .8f + fine * .25f);
        float a = atan2f(cv, cu);
        c = mix(c, hex(0x9ff0c4), band(r, .27f + .05f * sinf(a * 5), .012f, .04f) * .55f);
        break; }
    case 16: {
        float unused; c = paint(LL_LOAM, u, v, &unused);
        float lip = .26f + .09f * fabsf(sinf(u * 9.42f));
        c = mix(c, hex(0x371f38), band(v, lip + .03f, .01f, .05f) * .6f);
        c = mix(c, mix(hex(0x2fae98), hex(0x6adcb2), 1 - v * 3), v < lip ? 1 : 0);
        break; }
    case LL_SLATE: {
        c = mix(hex(0x4d5a80), hex(0x6f80a8), n);
        float w = v + .12f * sinf(u * 6.283f + .8f);
        c = mix(c, hex(0x36406299 >> 8), band(fmodf(w * 3 + 3, 1), .5f, .02f, .09f) * .75f);
        c = mix(c, hex(0x9fb0d4), band(fmodf(w * 3 + 3, 1), .62f, .01f, .06f) * .4f);
        break; }
    case LL_DUNE: {
        c = mix(hex(0xf2b48c), hex(0xffd3a8), n);
        c = mix(c, hex(0xd98f74), band(sinf((v * 4 + .35f * sinf(u * 6.283f)) * 6.283f), 1, .02f, .35f) * .5f);
        break; }
    case LL_COILWOOD: {
        float t = fmodf(u + v * 1 + 2, .5f) * 2;    // bark that winds around the trunk
        c = mix(hex(0xc2502f), hex(0xe98248), smooth(1 - fabsf(t - .5f) * 2));
        c = mix(c, hex(0x7c2a27), band(t, 0, .05f, .1f) + band(t, 1, .05f, .1f));
        c = mix(c, hex(0xffb272), (fine - .6f) * .8f);
        break; }
    case 17: {
        float a = atan2f(cv, cu) / 6.283f, t = fmodf(r * 7 - a + 4, 1);
        c = mix(hex(0xf0a164), hex(0xa8432c), band(t, .5f, .08f, .22f));
        break; }
    case LL_FROND: {
        float t = 0;
        for (int i = 0; i < 5; i++) {
            float x = rnd3(77, i, 0, 0), y = rnd3(77, i, 1, 0), dx = u - x, dy = v - y;
            dx -= roundf(dx); dy -= roundf(dy);
            float d = sqrtf(dx * dx * 2.2f + dy * dy);
            t = fmaxf(t, 1 - d * 4.2f);
        }
        c = mix(hex(0xa8246f), hex(0xf576ae), t * 1.3f + n * .2f);
        break; }
    case LL_COILBOARD: {
        float t = fmodf(u * 3, 1);
        c = mix(hex(0xe89a5e), hex(0xf7bd80), n);
        c = mix(c, hex(0xb8643c), band(sinf((v * 2 + sinf(u * 9) * .2f) * 6.283f), 1, .01f, .2f) * .35f);
        c = mix(c, hex(0x8a3f2d), band(t, 0, .025f, .05f) + band(t, 1, .025f, .05f));
        break; }
    case LL_GLOWCAP: {
        c = mix(hex(0xffe9a0), hex(0xff9d3c), v * .9f + n * .2f);
        c = mix(c, hex(0xfffbe4), band(sinf(u * 18.85f), 1, .02f, .3f) * .55f);
        break; }
    case 18: c = mix(hex(0xfffbe4), hex(0xffa64a), r * 1.7f); break;
    case LL_TIDEGLASS: {
        float e = fmaxf(fabsf(cu), fabsf(cv));
        c = mix(hex(0x79e0ea), hex(0xe4ffff), band(u + v, .8f, .05f, .08f));
        *alpha = e > .44f ? .85f : .26f + .3f * band(u + v, .8f, .05f, .08f);
        break; }
    case LL_EMBER: case LL_LUMEN: {
        float unused; c = paint(LL_SLATE, u, v, &unused);
        bool hot = slot == LL_EMBER;
        float t = band(u, .5f + .22f * sinf(v * 6.283f + (hot ? 0 : 2)), .05f, .07f) + band(v, .5f + .3f * sinf(u * 6.283f), .02f, .05f) * .7f;
        c = mix(c, hot ? hex(0xff7a2e) : hex(0xb9a2ff), t);
        c = mix(c, hot ? hex(0xffe08a) : hex(0xf2ecff), (t - .85f) * 3);
        break; }
    case LL_BRICK: {   // interlocking curved scales
        float row = floorf(v * 3), x = fmodf(u * 2 + (((int)row & 1) ? .5f : 0), 1) - .5f, y = v * 3 - row;
        float d = sqrtf(x * x * 1.6f + (y - .1f) * (y - .1f));
        c = mix(hex(0xc94f5c), hex(0xf0837a), 1 - y * .8f + n * .2f);
        c = mix(c, hex(0x6b2440), band(d, .74f, .04f, .08f) + (d > .74f ? 1 : 0));
        break; }
    case LL_MERE:
        c = mix(hex(0x2b6fd6), hex(0x63c3f2), n);
        c = mix(c, hex(0xd2f5ff), band(sinf((v * 2 + .3f * sinf(u * 6.283f)) * 6.283f), 1, .01f, .1f) * .5f);
        *alpha = .72f; break;
    case LL_ROOTSTONE:
        c = mix(hex(0x231a33), hex(0x46325e), n);
        c = mix(c, hex(0x7d5aa0), band(n, .5f, .01f, .04f) * .7f); break;
    case LL_CLOUD:
        c = mix(hex(0xdcd8f5), hex(0xffffff), n * .9f + fine * .3f); break;
    default: c = hex(0xff00ff);
    }
    return c;
}
void ll_paint_atlas(uint8_t *out) {
    memset(out, 0, LL_ATLAS * LL_ATLAS * 4);
    for (int slot = 1; slot < 19; slot++) for (int y = 0; y < LL_TILE; y++) for (int x = 0; x < LL_TILE; x++) {
        float u = (x + .5f) / LL_TILE, v = (y + .5f) / LL_TILE, a;
        RGB c = paint(slot, u, v, &a);
        // A soft pillow edge: light from the top left, shade at the bottom right.
        float e = fminf(fminf(u, v), fminf(1 - u, 1 - v));
        float rim = 1 - smooth(fminf(1, e / .09f));
        if (slot != LL_MERE && slot != LL_GLOWCAP && slot != 18) c = mix(c, u + v < 1 ? hex(0xffffff) : hex(0x1a1030), rim * (u + v < 1 ? .2f : .3f));
        for (int s = 0; s < 8; s++) {
            float k = .16f + .84f * s / 7.f;
            float col[3] = { c.r * (k * .92f + .08f * k * k), c.g * k, c.b * lerp(k, 1, .12f) };  // shadows lean blue
            uint8_t *q = out + (((size_t)(s * 2 + slot / 16) * LL_TILE + y) * LL_ATLAS + slot % 16 * LL_TILE + x) * 4;
            for (int i = 0; i < 3; i++) q[i] = (uint8_t)(fminf(1, fmaxf(0, col[i])) * 255);
            q[3] = (uint8_t)(a * 255);
        }
    }
}

// ---------- rules ----------
void ll_set_free_build(LLWorld *w, bool on) { w->free_build = on; }
bool ll_free_build(const LLWorld *w) { return w->free_build; }
int ll_count(const LLWorld *w, int b) { return b > 0 && b < LL_BLOCK_COUNT ? w->counts[b] : 0; }
int ll_pick(const LLWorld *w) { return w->pick; }
int ll_hearts(const LLWorld *w) { return w->hearts; }
void ll_heal_full(LLWorld *w) { w->hearts = 10; }
float ll_dig_time(const LLWorld *w, int b) {
    if (b <= 0 || b >= LL_BLOCK_COUNT || DIG[b] < 0) return -1;
    if (w->free_build) return .3f;
    if (b == LL_LUMEN && w->pick < 1) return -1;
    return DIG[b] / (1 + w->pick * .9f);
}
bool ll_dig(LLWorld *w, int x, int y, int z) {
    int b = ll_get(w, x, y, z);
    if (ll_dig_time(w, b) < 0) return false;
    ll_set(w, x, y, z, LL_AIR);
    // Neighbouring water flows into the gap.
    if (ll_get(w, x, y + 1, z) == LL_MERE || ll_get(w, x + 1, y, z) == LL_MERE || ll_get(w, x - 1, y, z) == LL_MERE
        || ll_get(w, x, y, z + 1) == LL_MERE || ll_get(w, x, y, z - 1) == LL_MERE) ll_set(w, x, y, z, LL_MERE);
    if (!w->free_build) w->counts[b == LL_TURF ? LL_LOAM : b]++;
    return true;
}
bool ll_place(LLWorld *w, int x, int y, int z, int b, const LLPlayer *p) {
    if (!inside(w, x, y, z) || b <= 0 || b >= LL_BLOCK_COUNT || ll_solid(ll_get(w, x, y, z))) return false;
    if (!w->free_build && w->counts[b] < 1) return false;
    if (p && p->x + .3f > x && p->x - .3f < x + 1 && p->z + .3f > z && p->z - .3f < z + 1 && p->y < y + 1 && p->y + 1.7f > y) return false;
    if (!ll_set(w, x, y, z, b)) return false;
    if (!w->free_build) w->counts[b]--;
    return true;
}
int ll_recipe_count(void) { return (int)(sizeof RECIPES / sizeof *RECIPES); }
const LLRecipe *ll_recipe(int i) { return i >= 0 && i < ll_recipe_count() ? &RECIPES[i] : NULL; }
bool ll_can_craft(const LLWorld *w, int i) {
    const LLRecipe *r = ll_recipe(i);
    if (!r || (!r->out_block && w->pick >= r->out_count)) return false;
    for (int k = 0; k < 3; k++) if (r->in_block[k] && w->counts[r->in_block[k]] < r->in_count[k]) return false;
    return true;
}
bool ll_craft(LLWorld *w, int i) {
    if (!ll_can_craft(w, i)) return false;
    const LLRecipe *r = &RECIPES[i];
    for (int k = 0; k < 3; k++) if (r->in_block[k]) w->counts[r->in_block[k]] -= r->in_count[k];
    if (r->out_block) w->counts[r->out_block] += r->out_count; else w->pick = r->out_count;
    return true;
}

// ---------- movement ----------
// The ground at y = 0 is solid in a room (your real floor); elsewhere you can fall to y = 0 and stop.
static bool blocked(const LLWorld *w, float x, float y, float z, float r, float tall) {
    if (y < -.001f) return true;
    for (int c = (int)floorf(z - r); c <= (int)floorf(z + r); c++)
        for (int a = (int)floorf(x - r); a <= (int)floorf(x + r); a++)
            for (int h = (int)floorf(y + .001f); h <= (int)floorf(y + tall); h++)
                if (ll_solid(ll_get(w, a, h, c))) return true;
    return false;
}
static float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
static void slide(const LLWorld *w, float *x, float *y, float *z, float dx, float dz, float r, float tall) {
    float len = sqrtf(dx * dx + dz * dz);
    int steps = 1 + (int)(len / .2f);
    if (steps > 64) steps = 64;
    for (int i = 0; i < steps; i++) for (int axis = 0; axis < 2; axis++) {
        float nx = *x + (axis ? 0 : dx / steps), nz = *z + (axis ? dz / steps : 0);
        nx = clampf(nx, r, w->sx - r); nz = clampf(nz, r, w->sz - r);
        if (!blocked(w, nx, *y, nz, r, tall)) { *x = nx; *z = nz; }
        else {
            float up = floorf(*y + .001f) + 1;     // hop up one block when there is headroom
            if (!blocked(w, *x, up, *z, r, tall) && !blocked(w, nx, up, nz, r, tall)) { *x = nx; *z = nz; *y = up; }
        }
    }
}
static bool fall(const LLWorld *w, float x, float *y, float z, float *vy, float r, float tall, float g, float dt) {
    *vy = fmaxf(*vy - g * dt, -30);
    float want = *y + *vy * dt;
    while (fabsf(want - *y) > 1e-6f) {
        float s = clampf(want - *y, -.25f, .25f);
        if (blocked(w, x, *y + s, z, r, tall)) {
            bool down = s < 0;
            if (down) *y = fmaxf(0, ceilf(*y + s - .001f) > *y + .002f ? floorf(*y + .001f) : ceilf(*y + s - .001f));
            *vy = 0;
            return down;
        }
        *y += s;
    }
    return false;
}
void ll_player_step(const LLWorld *w, LLPlayer *p, float dx, float dz, bool jump, float dt) {
    const float r = .3f, tall = 1.7f;
    if (dt > .05f) dt = .05f;
    for (int i = 0; i < w->sy && blocked(w, p->x, p->y, p->z, r, tall); i++) p->y = floorf(p->y + .001f) + 1;  // never stay stuck
    p->in_water = ll_get(w, (int)floorf(p->x), (int)floorf(p->y + .6f), (int)floorf(p->z)) == LL_MERE;
    slide(w, &p->x, &p->y, &p->z, dx, dz, r, tall);
    if (jump && (p->grounded || p->in_water)) p->vy = p->in_water ? 4 : 8.2f;
    if (p->in_water && !jump) p->vy = clampf(p->vy, -1.5f, 4);
    p->grounded = fall(w, p->x, &p->y, p->z, &p->vy, r, tall, p->in_water ? 6 : 24, dt);
}

// ---------- time and creatures ----------
float ll_time(const LLWorld *w) { return w->time; }
void ll_set_time(LLWorld *w, float t) { w->time = t - floorf(t); }
float ll_daylight(const LLWorld *w) { return clampf(sinf(w->time * 6.2831853f) * 2.2f + .55f, 0, 1); }
bool ll_night(const LLWorld *w) { return ll_daylight(w) < .15f; }
const LLCreature *ll_creature(const LLWorld *w, int i) { return i >= 0 && i < LL_MAX_CREATURES ? &w->mobs[i] : NULL; }
static bool near_lamp(const LLWorld *w, float x, float y, float z) {
    for (int c = -6; c <= 6; c++) for (int a = -6; a <= 6; a++) for (int h = -3; h <= 4; h++)
        if (ll_get(w, (int)floorf(x) + a, (int)floorf(y) + h, (int)floorf(z) + c) == LL_GLOWCAP) return true;
    return false;
}
static void spawn(LLWorld *w, const LLPlayer *p, int kind) {
    int slot = -1;
    for (int i = 0; i < LL_MAX_CREATURES && slot < 0; i++) if (!w->mobs[i].kind) slot = i;
    if (slot < 0) return;
    for (int tries = 0; tries < 12; tries++) {
        float a = frand(w) * 6.283f, d = w->kind == LL_KIND_LAND ? 10 + frand(w) * 12 : 5 + frand(w) * 6;
        float x = p->x + cosf(a) * d, z = p->z + sinf(a) * d;
        if (w->kind == LL_KIND_ISLAND) { x = 3 + frand(w) * (w->sx - 6); z = 3 + frand(w) * (w->sz - 6); }
        if (x < 1 || z < 1 || x > w->sx - 1 || z > w->sz - 1) continue;
        int y = ll_top(w, (int)x, (int)z), under = ll_get(w, (int)x, y - 1, (int)z);
        if (y >= w->sy - 2 || ll_get(w, (int)x, y, (int)z) == LL_MERE) continue;
        if (w->kind != LL_KIND_ROOM && (y < 1 || under == LL_FROND)) continue;
        if (kind == LL_GLOOMLING && near_lamp(w, x, (float)y, z)) continue;
        w->mobs[slot] = (LLCreature){ .kind = kind, .x = x, .y = (float)y, .z = z, .yaw = a, .tx = x, .tz = z,
                                      .health = kind == LL_GLOOMLING ? 3 : 2, .uid = w->next_uid++ };
        return;
    }
}
int ll_tick(LLWorld *w, const LLPlayer *p, float dt) {
    if (dt > .1f) dt = .1f;
    ll_set_time(w, w->time + dt / 600);     // a full day lasts ten minutes
    bool night = ll_night(w);
    int damage = 0, tufts = 0, glooms = 0;
    for (int i = 0; i < LL_MAX_CREATURES; i++) {
        LLCreature *m = &w->mobs[i];
        if (!m->kind) continue;
        float dx = p->x - m->x, dz = p->z - m->z, dist = sqrtf(dx * dx + dz * dz);
        bool gloom = m->kind == LL_GLOOMLING;
        if ((gloom && !night) || (w->kind == LL_KIND_LAND && dist > 40)) { m->kind = 0; continue; }
        if (gloom) glooms++; else tufts++;
        m->timer -= dt; m->hurt = fmaxf(0, m->hurt - dt); m->cooldown = fmaxf(0, m->cooldown - dt);
        bool hunts = gloom && !w->free_build && w->kind != LL_KIND_ISLAND && dist < 16;
        float speed = gloom ? 1.7f : .8f;
        if (m->hurt > 0) speed = 3.2f;
        else if (hunts) { m->tx = p->x; m->tz = p->z; }
        else if (m->timer <= 0) {
            m->timer = 2 + frand(w) * 5;
            m->tx = m->x + (frand(w) - .5f) * 9; m->tz = m->z + (frand(w) - .5f) * 9;
        }
        float gx = m->tx - m->x, gz = m->tz - m->z, gl = sqrtf(gx * gx + gz * gz);
        if (gl > (hunts ? .9f : .3f)) {
            float sx = gx / gl * speed * dt, sz = gz / gl * speed * dt, ax = m->x + gx / gl * .6f, az = m->z + gz / gl * .6f;
            // Do not wander off cliffs, off the island or into water.
            int g = ll_top(w, (int)floorf(ax), (int)floorf(az));
            bool safe = w->kind == LL_KIND_ROOM || (g > 0 && (m->y - g < 3 || gloom) && ll_get(w, (int)floorf(ax), (int)floorf(m->y), (int)floorf(az)) != LL_MERE);
            if (safe) slide(w, &m->x, &m->y, &m->z, sx, sz, .3f, .7f); else if (!hunts) m->timer = 0;
            m->yaw = atan2f(gx, gz);
        }
        fall(w, m->x, &m->y, m->z, &m->vy, .3f, .7f, 20, dt);
        if (hunts && dist < 1.3f && fabsf(p->y - m->y) < 1.6f && m->cooldown <= 0) { damage++; m->cooldown = 1.4f; }
    }
    w->spawn -= dt;
    if (w->spawn <= 0) {
        w->spawn = 4;
        if (tufts < (w->kind == LL_KIND_LAND ? 6 : 3)) spawn(w, p, LL_TUFTLING);
        if (night && glooms < (w->kind == LL_KIND_LAND ? 5 : 3)) spawn(w, p, LL_GLOOMLING);
    }
    if (damage) { w->hearts -= damage; if (w->hearts < 0) w->hearts = 0; w->regen = 0; }
    else if (w->hearts > 0 && w->hearts < 10 && (w->regen += dt) > 6) { w->hearts++; w->regen = 0; }
    return damage;
}
bool ll_hit_creature(LLWorld *w, int i, float dx, float dz) {
    if (i < 0 || i >= LL_MAX_CREATURES || !w->mobs[i].kind) return false;
    LLCreature *m = &w->mobs[i];
    float l = sqrtf(dx * dx + dz * dz);
    if (l < .001f) { dx = 1; dz = 0; l = 1; }
    m->hurt = .5f; m->vy = 5; m->cooldown = 1;
    m->tx = m->x + dx / l * 4; m->tz = m->z + dz / l * 4; m->timer = 2;
    m->health -= 1 + w->pick;
    if (m->health > 0) return false;
    if (!w->free_build) w->counts[m->kind == LL_GLOOMLING ? LL_EMBER : LL_CLOUD]++;
    m->kind = 0;
    return true;
}

// ---------- saving ----------
typedef struct {
    char magic[4]; uint32_t version, seed; int32_t kind, pick, hearts, free_build, counts[LL_BLOCK_COUNT];
    float time, px, py, pz; uint32_t runs;
} Header;
uint8_t *ll_save(const LLWorld *w, const LLPlayer *p, size_t *size) {
    size_t total = (size_t)w->sx * w->sy * w->sz;
    uint8_t *out = malloc(sizeof(Header) + total * 3);
    if (!out) return NULL;
    Header h = { .magic = { 'L','O','A','M' }, .version = 1, .seed = w->seed, .kind = w->kind, .pick = w->pick,
                 .hearts = w->hearts, .free_build = w->free_build, .time = w->time, .px = p->x, .py = p->y, .pz = p->z };
    memcpy(h.counts, w->counts, sizeof h.counts);
    uint8_t *q = out + sizeof h;
    for (size_t i = 0; i < total;) {
        size_t n = 1;
        while (i + n < total && n < 65535 && w->cells[i + n] == w->cells[i]) n++;
        *q++ = w->cells[i]; *q++ = n & 255; *q++ = (uint8_t)(n >> 8);
        i += n; h.runs++;
    }
    memcpy(out, &h, sizeof h);
    *size = (size_t)(q - out);
    return out;
}
LLWorld *ll_load(const uint8_t *d, size_t size, LLPlayer *p) {
    Header h;
    if (!d || size < sizeof h) return NULL;
    memcpy(&h, d, sizeof h);
    if (memcmp(h.magic, "LOAM", 4) || h.version != 1 || (size - sizeof h) / 3 != h.runs || (size - sizeof h) % 3) return NULL;
    if (!isfinite(h.time) || !isfinite(h.px) || !isfinite(h.py) || !isfinite(h.pz)) return NULL;
    LLWorld *w = alloc_world(h.kind, h.seed);
    if (!w) return NULL;
    size_t total = (size_t)w->sx * w->sy * w->sz, i = 0;
    const uint8_t *q = d + sizeof h;
    for (uint32_t r = 0; r < h.runs; r++, q += 3) {
        size_t n = q[1] | (size_t)q[2] << 8;
        if (q[0] >= LL_BLOCK_COUNT || !n || i + n > total) { ll_destroy(w); return NULL; }
        memset(w->cells + i, q[0], n);
        i += n;
    }
    if (i != total) { ll_destroy(w); return NULL; }
    for (int k = 0; k < LL_BLOCK_COUNT; k++) w->counts[k] = h.counts[k] < 0 ? 0 : h.counts[k];
    w->pick = h.pick < 0 ? 0 : h.pick > 2 ? 2 : h.pick;
    w->hearts = h.hearts < 1 ? 10 : h.hearts > 10 ? 10 : h.hearts;
    w->free_build = h.free_build != 0;
    ll_set_time(w, h.time);
    retop_all(w);
    *p = (LLPlayer){ .x = clampf(h.px, .5f, w->sx - .5f), .y = clampf(h.py, 0, (float)w->sy), .z = clampf(h.pz, .5f, w->sz - .5f) };
    return w;
}
void ll_free(void *p) { free(p); }
