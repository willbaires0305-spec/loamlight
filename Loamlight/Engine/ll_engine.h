// Loamlight engine: world, light, meshing, physics, crafting and creatures.
// Plain C, no dependencies, so it can be tested on any machine (see Tests/).
#ifndef LL_ENGINE_H
#define LL_ENGINE_H
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#define LL_CHUNK 16
#define LL_MAX_CREATURES 16
#define LL_TILE 64
#define LL_ATLAS 1024

enum {
    LL_AIR = 0, LL_LOAM, LL_TURF, LL_SLATE, LL_DUNE, LL_COILWOOD, LL_FROND,
    LL_COILBOARD, LL_GLOWCAP, LL_TIDEGLASS, LL_EMBER, LL_LUMEN, LL_BRICK,
    LL_MERE, LL_ROOTSTONE, LL_CLOUD, LL_BLOCK_COUNT
};
enum { LL_KIND_ROOM = 0, LL_KIND_ISLAND = 1, LL_KIND_LAND = 2 };
enum { LL_TUFTLING = 1, LL_GLOOMLING = 2 };
enum { LL_PART_SUN = 0, LL_PART_LAMP, LL_PART_GLASS, LL_PART_WATER, LL_PART_COUNT };

typedef struct LLWorld LLWorld;

typedef struct {
    float *positions;   // xyz per vertex
    float *normals;     // xyz per vertex
    float *uvs;         // uv per vertex, v = 0 at the bottom
    uint32_t *indices;
    int vertex_count, index_count;
} LLPart;
typedef struct { LLPart parts[LL_PART_COUNT]; } LLMesh;

typedef struct {
    int kind;           // 0 = empty slot
    float x, y, z, yaw;
    float vy, timer, hurt, cooldown, tx, tz;
    int health, uid;
} LLCreature;

typedef struct { float x, y, z, vy; bool grounded, in_water; } LLPlayer;

typedef struct {
    const char *name;
    int out_block, out_count;   // out_block 0 means "raise pick to out_count"
    int in_block[3], in_count[3];
} LLRecipe;

// World
LLWorld *ll_create(int kind, uint32_t seed);
void ll_destroy(LLWorld *w);
int  ll_kind(const LLWorld *w);
void ll_size(const LLWorld *w, int *x, int *y, int *z);
int  ll_get(const LLWorld *w, int x, int y, int z);
bool ll_set(LLWorld *w, int x, int y, int z, int block);
int  ll_top(const LLWorld *w, int x, int z);   // y just above the highest solid block
int  ll_block_total(const LLWorld *w);
const char *ll_block_name(int block);
bool ll_solid(int block);
void ll_spawn_point(const LLWorld *w, float *x, float *y, float *z);

// Meshing
int  ll_chunk_count(const LLWorld *w);
int  ll_next_dirty(LLWorld *w);                // chunk index, or -1
void ll_mark_all_dirty(LLWorld *w);
void ll_mesh(const LLWorld *w, int chunk, LLMesh *out);
void ll_mesh_free(LLMesh *m);
void ll_set_sun(LLWorld *w, float sun);        // 0..1
void ll_paint_atlas(uint8_t *rgba);            // LL_ATLAS * LL_ATLAS * 4 bytes
void ll_tile_origin(int block, int face, int shade, int *px, int *py);

// Turns a point on a block's surface into the block hit and the empty cell beside it.
bool ll_resolve_hit(const LLWorld *w, float x, float y, float z, int block[3], int place[3]);

// Rules
void  ll_set_free_build(LLWorld *w, bool on);
bool  ll_free_build(const LLWorld *w);
float ll_dig_time(const LLWorld *w, int block);   // seconds; < 0 means it cannot be dug yet
bool  ll_dig(LLWorld *w, int x, int y, int z);
bool  ll_place(LLWorld *w, int x, int y, int z, int block, const LLPlayer *body);
int   ll_count(const LLWorld *w, int block);
int   ll_pick(const LLWorld *w);
int   ll_recipe_count(void);
const LLRecipe *ll_recipe(int i);
bool  ll_can_craft(const LLWorld *w, int i);
bool  ll_craft(LLWorld *w, int i);
int   ll_hearts(const LLWorld *w);
void  ll_heal_full(LLWorld *w);

// Movement, time and creatures
void  ll_player_step(const LLWorld *w, LLPlayer *p, float dx, float dz, bool jump, float dt);
float ll_time(const LLWorld *w);                  // 0..1, noon = 0.25, midnight = 0.75
void  ll_set_time(LLWorld *w, float t);
float ll_daylight(const LLWorld *w);              // 0..1
bool  ll_night(const LLWorld *w);
int   ll_tick(LLWorld *w, const LLPlayer *p, float dt);  // returns damage dealt to the player
const LLCreature *ll_creature(const LLWorld *w, int slot);
bool  ll_hit_creature(LLWorld *w, int slot, float dx, float dz);  // true if it was beaten

// Saving
uint8_t *ll_save(const LLWorld *w, const LLPlayer *p, size_t *size);  // free with ll_free
LLWorld *ll_load(const uint8_t *data, size_t size, LLPlayer *p);      // NULL if unreadable
void ll_free(void *p);
#endif
