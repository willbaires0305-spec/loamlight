// cc -O2 -Wall -fsanitize=address,undefined -I Loamlight/Engine Tests/engine_tests.c Loamlight/Engine/ll_engine.c -lm -o /tmp/t && /tmp/t
#include "ll_engine.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
static void clear(LLWorld *w) { int a,b,c; ll_size(w,&a,&b,&c); for(int y=0;y<b;y++)for(int z=0;z<c;z++)for(int x=0;x<a;x++) ll_set(w,x,y,z,0); }
int main(void) {
    int b[3], p[3];
    for (int kind = 0; kind < 3; kind++) for (uint32_t seed = 1; seed < 9; seed++) {
        LLWorld *w = ll_create(kind, seed);
        int faces = 0;
        for (int c; (c = ll_next_dirty(w)) >= 0;) {
            LLMesh m; ll_mesh(w, c, &m);
            for (int k = 0; k < LL_PART_COUNT; k++) {
                LLPart *q = &m.parts[k]; faces += q->index_count / 6;
                for (int i = 0; i < q->index_count; i += 3) {   // winding must agree with the normal
                    float *A=q->positions+3*q->indices[i], *B=q->positions+3*q->indices[i+1], *C=q->positions+3*q->indices[i+2], *N=q->normals+3*q->indices[i];
                    float u[3]={B[0]-A[0],B[1]-A[1],B[2]-A[2]}, v[3]={C[0]-A[0],C[1]-A[1],C[2]-A[2]};
                    float d=(u[1]*v[2]-u[2]*v[1])*N[0]+(u[2]*v[0]-u[0]*v[2])*N[1]+(u[0]*v[1]-u[1]*v[0])*N[2];
                    if (!(d > .5f)) { CHECK(!"bad winding"); break; }
                }
                for (int i = 0; i < q->vertex_count*2; i++) if (!(q->uvs[i] >= 0 && q->uvs[i] <= 1)) { CHECK(!"uv range"); break; }
                if (k < 3) for (int i = 0; i + 5 < q->index_count; i += 600) {   // centre of a drawn face resolves back to its block
                    float *A=q->positions+3*q->indices[i], *C=q->positions+3*q->indices[i+2], *N=q->normals+3*q->indices[i];
                    CHECK(ll_resolve_hit(w,(A[0]+C[0])/2,(A[1]+C[1])/2,(A[2]+C[2])/2,b,p));
                    CHECK(p[0]-b[0]==(int)N[0] && p[1]-b[1]==(int)N[1] && p[2]-b[2]==(int)N[2]);
                }
            }
            ll_mesh_free(&m);
        }
        CHECK(kind == 0 ? faces == 0 : faces > 500);
        LLPlayer pl = {0}; ll_spawn_point(w, &pl.x, &pl.y, &pl.z);
        for (int i = 0; i < 200; i++) ll_player_step(w, &pl, 0, 0, false, .016f);
        CHECK(pl.grounded);
        if (kind == 2 && seed == 1) printf("land faces %d, spawn %.1f %.1f %.1f\n", faces, pl.x, pl.y, pl.z);
        // random walk plus random edits never leaves the player inside a block or out of the world
        srand(seed); int X,Y,Z; ll_size(w,&X,&Y,&Z); ll_set_free_build(w, true);
        for (int i = 0; i < 4000; i++) {
            ll_player_step(w, &pl, (rand()%200-100)/900.f, (rand()%200-100)/900.f, rand()%30==0, .016f);
            if (i % 5 == 0) ll_place(w, (int)pl.x+rand()%5-2, (int)pl.y+rand()%4-1, (int)pl.z+rand()%5-2, 1+rand()%7, &pl);
            if (i % 7 == 0) ll_dig(w, (int)pl.x+rand()%3-1, (int)pl.y+rand()%3-1, (int)pl.z+rand()%3-1);
            ll_tick(w, &pl, .1f);
            if (!(pl.x>0&&pl.z>0&&pl.x<X&&pl.z<Z&&pl.y>=0)) { CHECK(!"player escaped"); break; }
            if (ll_solid(ll_get(w,(int)pl.x,(int)(pl.y+.5f),(int)pl.z))) { CHECK(!"player in block"); break; }
        }
        size_t n; uint8_t *s = ll_save(w,&pl,&n); LLPlayer q; LLWorld *r = ll_load(s,n,&q);
        CHECK(r != NULL);
        if (r) { bool same = true; for (int y=0;y<Y;y++)for(int z=0;z<Z;z++)for(int x=0;x<X;x++) same &= ll_get(w,x,y,z)==ll_get(r,x,y,z);
            CHECK(same); CHECK(fabsf(q.x-pl.x)<.01f); ll_destroy(r); }
        CHECK(!ll_load(s, n-1, &q)); s[0]='X'; CHECK(!ll_load(s,n,&q)); ll_free(s); ll_destroy(w);
    }
    // gathering, crafting and placing
    LLWorld *w = ll_create(LL_KIND_ROOM, 1); LLPlayer pl = { .x=32.5f, .z=32.5f };
    CHECK(!ll_place(w,30,0,30,LL_COILWOOD,&pl));
    for (int i=0;i<2;i++) { ll_set(w,30,0,30,LL_COILWOOD); CHECK(ll_dig(w,30,0,30)); }
    ll_set(w,30,0,30,LL_TURF); ll_dig(w,30,0,30); ll_set(w,30,0,30,LL_LOAM); ll_dig(w,30,0,30);
    CHECK(ll_count(w,LL_COILWOOD)==2 && ll_count(w,LL_LOAM)==2);
    CHECK(ll_craft(w,0) && ll_count(w,LL_COILBOARD)==4);
    CHECK(ll_dig_time(w,LL_LUMEN)<0); CHECK(ll_craft(w,1) && ll_pick(w)==1); CHECK(!ll_craft(w,1)); CHECK(ll_dig_time(w,LL_LUMEN)>0);
    CHECK(!ll_place(w,32,0,32,LL_COILWOOD,&pl));            // not inside yourself
    CHECK(ll_place(w,34,0,32,LL_COILWOOD,&pl)); CHECK(!ll_place(w,34,0,32,LL_COILWOOD,&pl)); CHECK(ll_dig_time(w,LL_ROOTSTONE)<0);
    // one-block steps are climbed, two-block walls are not
    clear(w); ll_set(w,34,0,32,LL_SLATE); for(int i=0;i<40;i++) ll_player_step(w,&pl,.05f,0,false,.016f);
    CHECK(pl.x>34 ); clear(w); pl=(LLPlayer){.x=32.5f,.z=32.5f}; ll_set(w,34,0,32,LL_SLATE); ll_set(w,34,1,32,LL_SLATE);
    for(int i=0;i<60;i++) ll_player_step(w,&pl,.05f,0,false,.016f); CHECK(pl.x<33.8f && pl.y<.01f);
    // night creatures hunt, lamps and daylight clear them
    clear(w); ll_set_time(w,.7f); int dmg=0, seen=0; pl=(LLPlayer){.x=32.5f,.z=32.5f};
    for(int i=0;i<600;i++){ dmg+=ll_tick(w,&pl,.05f); for(int k=0;k<LL_MAX_CREATURES;k++) seen|=ll_creature(w,k)->kind==LL_GLOOMLING; }
    CHECK(seen && dmg>0 && ll_hearts(w)<10);
    for(int k=0;k<LL_MAX_CREATURES;k++) if(ll_creature(w,k)->kind){ int h=0; while(!ll_hit_creature(w,k,1,0)&&h<9)h++; CHECK(h<9); }
    ll_set_time(w,.25f); ll_tick(w,&pl,.05f); for(int k=0;k<LL_MAX_CREATURES;k++) CHECK(ll_creature(w,k)->kind!=LL_GLOOMLING);
    CHECK(ll_daylight(w)==1); ll_destroy(w);
    printf("%d checks, %d failed\n", checks, fails); return fails != 0;
}
