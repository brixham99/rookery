/* Rookery - Modern Game Studio experiment #2.
 *
 * Antarctic summer. A lone penguin has lost its flock. Five stragglers are
 * scattered across the snowfields, each calling out with little breath-puffs.
 * Gather them all - they fall in line behind you - and lead everyone home to
 * the rookery on the point, where the rest of the colony is waiting.
 *
 * Everything is procedural: terrain, icebergs, sky, penguins, particles.
 */
#include "loop.h"
#include "noise.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define N       256
#define CELL    2.0f
#define EXT     (N * CELL * 0.5f)      /* world spans -EXT..EXT */
#define NG      (N + 1)                /* vertex grid */
#define SEA     0.0f
#define CHUNK   16
#define NCH     (N / CHUNK)
#define FAR     720.0f
#define FOV     (62.0f * MGS_PI / 180.0f)
#define NFLOE   16
#define NBODY   (NFLOE + 3)            /* floes + rookery + start + colony berg */
#define NLOST   5
#define NCOLONY 34
#define NTRAIL  600
#define NSNOW   2400
#define NSPRAY  420
#define NSPARK  256

enum { B_BERG, B_ROOKERY, B_ROCK };
enum { S_PLAY, S_FINALE };

typedef struct { float x, z, sx, sz, h, rot; int kind; uint32_t seed; } body;
typedef struct {
    vec3 p; float yaw, phase, call_t, called; int following, slot;
} penguin;
typedef struct { float x, y, z, seed, life; } puff;
typedef struct { vec3 p, v; float life, seed; } spark;

static float HGT[NG * NG], MSK[NG * NG], POOL[NG * NG], ROCK[NG * NG], SHD[NG * NG], BLUE[NG * NG];
static float CHMIN[NCH * NCH], CHMAX[NCH * NCH];

static struct {
    uint32_t seed, rng;
    float t;
    int state, nohud, autopilot;
    float tod;                          /* 0..1, 0.5 = high sun */
    body b[NBODY]; int nb;
    vec3 rookery, start;
    float rook_r;
    /* player */
    vec3 pos; float yaw, speed, waddle, slide;
    int swimming;
    /* followers: trail of player positions */
    float trail[NTRAIL][2]; int trail_head, trail_n;
    float trail_dist[NTRAIL];
    penguin lost[NLOST]; int nf;
    penguin col[NCOLONY];
    /* camera */
    float cam_yaw, orbit;
    vec3 cam, look;
    mat4 proj;
    /* particles */
    puff snow[NSNOW], spray[NSPRAY];
    spark sp[NSPARK]; int nsp;
    float cheer, player_call;
    int w, h;
    /* lighting */
    vec3 sun, sunc, amb, sky_top, sky_hor, sky_sun;
} G;

/* ---------------- terrain ---------------- */

static inline float g_at(const float *a, int i, int j) {
    i = i < 0 ? 0 : i > N ? N : i;
    j = j < 0 ? 0 : j > N ? N : j;
    return a[j * NG + i];
}
static float bil(const float *a, float x, float z) {
    float fx = (x + EXT) / CELL, fz = (z + EXT) / CELL;
    int i = (int)floorf(fx), j = (int)floorf(fz);
    float tx = fx - i, tz = fz - j;
    return lerpf(lerpf(g_at(a, i, j), g_at(a, i + 1, j), tx), lerpf(g_at(a, i, j + 1), g_at(a, i + 1, j + 1), tx), tz);
}
static float gh(float x, float z) { return bil(HGT, x, z); }
static float surface(float x, float z) { float h = gh(x, z); return h > SEA ? h : SEA; }

static float body_height(const body *b, float x, float z) {
    float dx = x - b->x, dz = z - b->z;
    float c = cosf(b->rot), s = sinf(b->rot);
    float u = (dx * c + dz * s) / b->sx, v = (-dx * s + dz * c) / b->sz;
    float n1 = mgs_fbm2(u * 1.3f + 3.0f, v * 1.3f + 7.0f, 3, 64, b->seed);
    float n2 = mgs_fbm2(u * 4.0f + 1.0f, v * 4.0f + 2.0f, 3, 64, b->seed + 5);
    float d = sqrtf(u * u + v * v) * (0.78f + 0.44f * n1);
    if (d >= 1.0f) return SEA - 40.0f;
    float t = 1.0f - d;
    if (b->kind == B_ROOKERY) return b->h * powf(t, 0.85f) * (0.92f + 0.16f * n2);
    if (b->kind == B_ROCK) {   /* jagged nunatak */
        float ridge = 1.0f - fabsf(n2 * 2.0f - 1.0f);
        return b->h * powf(t, 1.3f) * (0.55f + 0.75f * ridge);
    }
    /* tabular iceberg: steep sides, lumpy flat top */
    float top = smoothstepf(0.0f, 0.16f, t);
    return b->h * top * (0.9f + 0.14f * n2) - 3.0f * (1.0f - top);
}

static void gen_world(uint32_t seed) {
    uint32_t r = seed * 747796405u + 2891336453u;
    G.nb = 0;
    /* the snowfield peninsula, running from the south-west toward the north-east */
    body *p = &G.b[G.nb++];
    *p = (body){ -20, 0, 215, 92, 0, -0.42f, B_BERG, mgs_rand(&r) };
    /* the rookery point at the far end */
    body *rk = &G.b[G.nb++];
    *rk = (body){ 176, -104, 46, 38, 6.5f, 0.3f, B_ROOKERY, mgs_rand(&r) };
    /* a rocky nunatak rising out of the ice */
    body *nu = &G.b[G.nb++];
    *nu = (body){ -70, -120, 60, 44, 58, 0.8f, B_ROCK, mgs_rand(&r) };
    /* tabular icebergs and floes offshore */
    for (int k = 0; k < NFLOE; k++) {
        body b; int ok = 0;
        for (int tries = 0; tries < 200 && !ok; tries++) {
            float a = mgs_randf(&r) * 2 * MGS_PI, rad = 250 + mgs_randf(&r) * 420;
            b.x = cosf(a) * rad; b.z = sinf(a) * rad;
            float sx = 14 + mgs_randf(&r) * mgs_randf(&r) * 70;
            b.sx = sx; b.sz = sx * mgs_randr(&r, 0.55f, 1.0f);
            b.h = 4 + sx * mgs_randr(&r, 0.12f, 0.3f);
            b.rot = mgs_randf(&r) * MGS_PI; b.kind = B_BERG; b.seed = mgs_rand(&r);
            ok = 1;
            /* keep away from the peninsula: sample its centre line */
            for (float s = -1.0f; s <= 1.0f && ok; s += 0.1f) {
                float px = p->x + cosf(p->rot) * s * p->sx, pz = p->z + sinf(p->rot) * s * p->sx;
                float dx = b.x - px, dz = b.z - pz;
                if (dx * dx + dz * dz < (p->sz + b.sx + 30) * (p->sz + b.sx + 30)) ok = 0;
            }
        }
        if (ok) G.b[G.nb++] = b;
    }

    for (int j = 0; j <= N; j++)
        for (int i = 0; i <= N; i++) {
            float x = -EXT + i * CELL, z = -EXT + j * CELL;
            float u = i * (3.0f / N), v = j * (3.0f / N);
            int k = j * NG + i;
            float base = SEA - 9.0f + 2.0f * mgs_fbm2(u * 2, v * 2, 3, 6, seed + 11);
            float h = base, m = 0;
            /* peninsula with a soft, noisy coast */
            {
                float dx = x - p->x, dz = z - p->z, c = cosf(p->rot), s = sinf(p->rot);
                float a = (dx * c + dz * s) / p->sx, b2 = (-dx * s + dz * c) / p->sz;
                float n = mgs_fbm2(a * 1.6f + 5, b2 * 1.6f + 5, 4, 64, seed + 21);
                float d = sqrtf(a * a + b2 * b2) * (0.72f + 0.5f * n);
                m = 1.0f - smoothstepf(0.78f, 1.0f, d);
            }
            float snow = 3.0f + 9.0f * mgs_fbm2(u * 3, v * 3, 5, 9, seed + 31)
                       + 2.5f * mgs_fbm2(u * 14, v * 14, 3, 42, seed + 41);      /* sastrugi */
            float pr = mgs_fbm2(u * 9 + 4, v * 9 + 1, 3, 27, seed + 81);
            pr = 1.0f - fabsf(pr * 2.0f - 1.0f);                                 /* ridged noise */
            snow += 3.2f * powf(pr, 4.0f) * smoothstepf(0.4f, 0.7f, mgs_fbm2(u * 2 + 8, v * 2, 2, 6, seed + 91));
            h = lerpf(h, snow, smoothstepf(0.0f, 0.55f, m));
            for (int q = 1; q < G.nb; q++) {
                float bh = body_height(&G.b[q], x, z);
                if (bh > h) h = bh;
            }
            /* meltwater pools and blue-ice patches on the flats */
            float pool = mgs_fbm2(u * 5 + 9, v * 5 + 3, 3, 15, seed + 51);
            float blue = mgs_fbm2(u * 3 + 2, v * 3 + 8, 3, 9, seed + 61);
            POOL[k] = smoothstepf(0.63f, 0.72f, pool) * smoothstepf(0.55f, 0.8f, m);
            BLUE[k] = smoothstepf(0.58f, 0.72f, blue) * (1.0f - POOL[k]);
            if (POOL[k] > 0) h -= POOL[k] * 1.6f;          /* shallow melt basins */
            HGT[k] = h; MSK[k] = m;
            ROCK[k] = 0;
        }
    /* rock on the nunatak: where it pokes out of the snow, steep */
    for (int j = 0; j <= N; j++)
        for (int i = 0; i <= N; i++) {
            float x = -EXT + i * CELL, z = -EXT + j * CELL;
            int k = j * NG + i;
            float bh = body_height(nu, x, z);
            float steep = 0;
            {
                float hx = g_at(HGT, i + 1, j) - g_at(HGT, i - 1, j), hz = g_at(HGT, i, j + 1) - g_at(HGT, i, j - 1);
                steep = sqrtf(hx * hx + hz * hz) / (2 * CELL);
            }
            float n = mgs_fbm2(i * 0.05f, j * 0.05f, 3, 64, seed + 71);
            if (bh > SEA - 2 && bh >= HGT[k] - 0.5f) ROCK[k] = smoothstepf(0.25f, 0.7f, steep + n * 0.5f);
        }
    /* flatten a little stage at the rookery and find its centre height */
    G.rookery = v3(rk->x, 0, rk->z);
    G.rookery.y = gh(rk->x, rk->z);
    G.rook_r = 26;
    /* precomputed sun shadows (the sun never moves) */
    vec3 L = G.sun;
    float hl = sqrtf(L.x * L.x + L.z * L.z), slope = L.y / (hl > 1e-3f ? hl : 1e-3f);
    float dxs = L.x / hl, dzs = L.z / hl;
    for (int j = 0; j <= N; j++)
        for (int i = 0; i <= N; i++) {
            float x = -EXT + i * CELL, z = -EXT + j * CELL, h0 = HGT[j * NG + i];
            float occ = 0;
            for (float d = 3.0f; d < 420.0f; d *= 1.12f) {
                float hh = bil(HGT, x + dxs * d, z + dzs * d);
                float need = h0 + slope * d;
                float o = (hh - need) / (3.0f + d * 0.04f);
                if (o > occ) occ = o;
            }
            SHD[j * NG + i] = 1.0f - 0.5f * smoothstepf(0.0f, 0.35f, occ);
        }
    for (int k = 0; k < NCH * NCH; k++) { CHMIN[k] = 1e9f; CHMAX[k] = -1e9f; }
    for (int j = 0; j <= N; j++)
        for (int i = 0; i <= N; i++) {
            int ci = (j == N ? NCH - 1 : j / CHUNK) * NCH + (i == N ? NCH - 1 : i / CHUNK);
            float h = HGT[j * NG + i];
            if (h < CHMIN[ci]) CHMIN[ci] = h;
            if (h > CHMAX[ci]) CHMAX[ci] = h;
        }
}

/* ---------------- lighting ---------------- */

static void lighting(void) {
    float e = 9.0f * MGS_PI / 180.0f;                     /* low Antarctic-summer sun */
    float az = 0.62f;
    G.sun = v3_norm(v3_add(v3_scale(v3(sinf(az), 0, -cosf(az)), cosf(e)), v3(0, sinf(e), 0)));
    G.sunc = v3(1.25f, 1.10f, 0.88f);
    G.amb = v3(0.50f, 0.55f, 0.68f);
    G.sky_top = v3(22, 62, 176);
    G.sky_hor = v3(150, 196, 236);
    G.sky_sun = v3(255, 196, 132);
}

static inline vec3 lit(vec3 alb, vec3 n, float shadow) {
    float s = fmaxf(0, v3_dot(n, G.sun)) * shadow;
    float sky = 0.5f + 0.5f * n.y;
    vec3 l = v3_add(v3_mul(G.amb, v3(sky, sky, sky)), v3_scale(G.sunc, s * 0.95f));
    return v3_mul(alb, l);
}

/* ---------------- penguins ---------------- */

typedef struct { vec3 p; float yaw; float size; float phase; float speed; float slide; float lie; float look; } pgpose;


static pgpose Q; static float QC, QS, QCT, QST, QCP, QSP;
static vec3 P(float lx, float ly, float lz) {
    float sz = Q.size;
    float bob = fabsf(sinf(Q.phase)) * 0.05f * clampf(Q.speed / 3.0f, 0, 1);
    vec3 l = v3(lx, ly + bob + Q.lie * 0.18f, lz);
    float y = l.y * QCP - l.z * QSP, z = l.y * QSP + l.z * QCP;       /* pitch about x */
    float x2 = l.x * QCT - y * QST, y2 = l.x * QST + y * QCT;          /* roll about z */
    return v3_add(Q.p, v3_scale(v3(x2 * QC + z * QS, y2, -x2 * QS + z * QC), sz));
}

/* Emperor-like low-poly penguin in local space: faces +z. */
static void draw_penguin(mgs_rt *rt, const pgpose *q) {
    float c = cosf(q->yaw), s = sinf(q->yaw);
    float waddle = sinf(q->phase) * (q->slide > 0.5f ? 0.04f : 0.16f) * clampf(q->speed / 3.0f, 0.2f, 1.0f);
    float lie = q->lie;                          /* 0 upright .. 1 on belly */
    float tilt = waddle * (1 - lie) + 0;
    float ct = cosf(tilt), st = sinf(tilt);
    /* body pitch forward when tobogganing */
    float pitch = lie * 1.35f;
    float cp = cosf(pitch), sp = sinf(pitch);
    Q = *q; QC = c; QS = s; QCT = ct; QST = st; QCP = cp; QSP = sp;
    vec3 black = v3(26, 28, 40), white = v3(246, 246, 240), gold = v3(255, 196, 58), orange = v3(236, 132, 40);
    /* rings of the body */
    enum { RS = 7, RR = 6 };
    static const float ry[RR] = { 0.02f, 0.26f, 0.62f, 0.92f, 1.08f, 1.30f };
    static const float rr[RR] = { 0.12f, 0.25f, 0.29f, 0.24f, 0.15f, 0.19f };
    static const float rf[RR] = { 0.14f, 0.28f, 0.32f, 0.26f, 0.16f, 0.20f };
    vec3 ring[RR][RS]; vec3 col[RR][RS];
    for (int j = 0; j < RR; j++)
        for (int i = 0; i < RS; i++) {
            float a = i * 2 * MGS_PI / RS;
            float lx = sinf(a) * rr[j], lz = cosf(a) * rf[j];
            ring[j][i] = P(lx, ry[j], lz);
            float front = cosf(a);                       /* +1 belly (front), -1 back */
            float w = smoothstepf(-0.25f, 0.35f, front);
            vec3 alb = v3_lerp(black, white, w);
            if (j >= 4 && front > 0.3f) alb = v3_lerp(alb, gold, 0.0f);
            float side = fabsf(sinf(a));
            if (j == 4) alb = v3_lerp(alb, gold, 0.85f * smoothstepf(-0.2f, 0.5f, front + side * 0.6f));   /* golden neck collar */
            if (j == 5) alb = black;
            col[j][i] = alb;
        }
    for (int j = 0; j + 1 < RR; j++)
        for (int i = 0; i < RS; i++) {
            int k = (i + 1) % RS;
            vec3 a = ring[j][i], b = ring[j][k], cc = ring[j + 1][i], d = ring[j + 1][k];
            vec3 cen = v3_scale(v3_add(v3_add(a, b), v3_add(cc, d)), 0.25f);
            vec3 n = v3_norm(v3_cross(v3_sub(b, a), v3_sub(cc, a)));
            vec3 mid = v3_add(q->p, v3(0, 0.55f * q->size, 0));
            if (v3_dot(n, v3_sub(cen, mid)) < 0) n = v3_scale(n, -1);
            vec3 lc = lit(v3(1, 1, 1), n, 1.0f);
            mgs_tri(rt, a, b, cc, v3_mul(col[j][i], lc), v3_mul(col[j][k], lc), v3_mul(col[j + 1][i], lc), 0);
            mgs_tri(rt, b, d, cc, v3_mul(col[j][k], lc), v3_mul(col[j + 1][k], lc), v3_mul(col[j + 1][i], lc), 0);
        }
    /* crown of the head */
    vec3 top = P(0, 1.42f, 0.0f);
    for (int i = 0; i < RS; i++) {
        int k = (i + 1) % RS;
        vec3 n = v3_norm(v3_cross(v3_sub(ring[RR - 1][k], ring[RR - 1][i]), v3_sub(top, ring[RR - 1][i])));
        mgs_tri(rt, ring[RR - 1][i], ring[RR - 1][k], top, lit(col[RR - 1][i], n, 1), lit(col[RR - 1][k], n, 1), lit(black, n, 1), 0);
    }
    /* beak */
    vec3 bk0 = P(-0.05f, 1.18f, 0.16f), bk1 = P(0.05f, 1.18f, 0.16f), bk2 = P(0, 1.12f, 0.19f), tip = P(0, 1.10f, 0.42f);
    mgs_tri_flat(rt, bk0, bk1, tip, lit(orange, v3(0, 0.7f, 0.7f), 1), 0);
    mgs_tri_flat(rt, bk1, bk2, tip, lit(v3_scale(orange, 0.85f), v3(0.7f, 0, 0.7f), 1), 0);
    mgs_tri_flat(rt, bk2, bk0, tip, lit(v3_scale(orange, 0.85f), v3(-0.7f, 0, 0.7f), 1), 0);
    /* flippers: swing while walking, spread when tobogganing */
    float swing = sinf(q->phase) * 0.35f * (1 - lie) + lie * 1.1f;
    for (int sd = -1; sd <= 1; sd += 2) {
        float sw = swing * sd;
        vec3 r0 = P(sd * 0.27f, 0.78f, 0.06f), r1 = P(sd * 0.27f, 0.66f, -0.08f);
        vec3 tp = P(sd * (0.34f + 0.12f * lie), 0.30f + 0.25f * lie + 0.1f * sw, -0.12f - 0.25f * sw - 0.3f * lie);
        vec3 n = v3_norm(v3_cross(v3_sub(r1, r0), v3_sub(tp, r0)));
        if (n.x * sd < 0) n = v3_scale(n, -1);
        mgs_tri_flat(rt, r0, r1, tp, lit(black, n, 1), 0);
    }
    /* feet */
    if (lie < 0.5f) {
        for (int sd = -1; sd <= 1; sd += 2) {
            float step = sinf(q->phase + (sd > 0 ? 0 : MGS_PI)) * 0.12f * clampf(q->speed / 3, 0, 1);
            vec3 f0 = P(sd * 0.12f - 0.06f, 0.03f, -0.05f + step), f1 = P(sd * 0.12f + 0.06f, 0.03f, -0.05f + step);
            vec3 ft = P(sd * 0.12f, 0.03f, 0.2f + step);
            mgs_tri_flat(rt, f0, f1, ft, lit(orange, v3(0, 1, 0), 0.8f), 0);
        }
    }
}

/* soft blob shadow stretched away from the low sun */
static void blob_shadow(mgs_rt *rt, vec3 p, float r, float stretch) {
    vec3 L = G.sun;
    float hl = sqrtf(L.x * L.x + L.z * L.z);
    vec3 dir = v3(-L.x / hl, 0, -L.z / hl), side = v3(-dir.z, 0, dir.x);
    float len = r * stretch, wid = r * 0.9f;
    vec3 c = v3_add(p, v3_scale(dir, len * 0.45f));
    enum { NS = 10 };
    vec3 prev = v3(0, 0, 0);
    for (int i = 0; i <= NS; i++) {
        float a = i * 2 * MGS_PI / NS;
        vec3 v = v3_add(c, v3_add(v3_scale(dir, cosf(a) * len), v3_scale(side, sinf(a) * wid)));
        v.y = surface(v.x, v.z) + 0.06f;
        if (i > 0) {
            vec3 cc = c; cc.y = surface(c.x, c.z) + 0.06f;
            mgs_tri_flat(rt, cc, prev, v, v3(120, 138, 176), 0);
        }
        prev = v;
    }
}

/* ---------------- terrain drawing ---------------- */

static vec3 terrain_albedo(int k, vec3 n) {
    float h = HGT[k];
    float pool = POOL[k], blue = BLUE[k];
    vec3 snow = v3(252, 252, 255);
    vec3 shade_snow = v3(236, 242, 252);
    float v = mgs_hashf(k, 7, 3);
    vec3 c = v3_lerp(shade_snow, snow, 0.5f + 0.5f * v);
    float slope = 1.0f - n.y;
    c = v3_lerp(c, v3(160, 208, 236), smoothstepf(0.45f, 0.85f, slope) * (1.0f - ROCK[k]) * 0.4f);   /* blue ice on steep faces */
    /* blue ice where the snow is scoured */
    c = v3_lerp(c, v3(140, 204, 232), blue * 0.45f);
    /* meltwater pools: turquoise */
    float pw = smoothstepf(0.3f, 0.8f, pool);
    pw *= pw;
    c = v3_lerp(c, v3(36, 176, 196), pw);
    /* rock */
    c = v3_lerp(c, v3_lerp(v3(70, 62, 60), v3(110, 96, 86), v), ROCK[k]);
    /* underwater seabed fades to deep blue-green */
    if (h < SEA - 0.2f) {
        float d = clampf((SEA - h) / 8.0f, 0, 1);
        c = v3_lerp(v3(120, 170, 180), v3(16, 52, 92), d);
    }
    (void)n;
    return c;
}

static vec3 vnorm_grid(int i, int j) {
    float hx = g_at(HGT, i + 1, j) - g_at(HGT, i - 1, j);
    float hz = g_at(HGT, i, j + 1) - g_at(HGT, i, j - 1);
    return v3_norm(v3(-hx, 2 * CELL, -hz));
}

static void draw_water(mgs_rt *rt, float x0, float z0) {
    float x1 = x0 + CELL, z1 = z0 + CELL;
    float t = G.t;
    vec3 P[4] = { v3(x0, 0, z0), v3(x0, 0, z1), v3(x1, 0, z0), v3(x1, 0, z1) };
    vec3 C[4];
    for (int i = 0; i < 4; i++) {
        float ph = t * 1.1f + P[i].x * 0.05f + P[i].z * 0.07f;
        P[i].y = SEA + 0.10f * sinf(ph) + 0.05f * sinf(ph * 2.3f + 1.0f);
        float depth = SEA - gh(P[i].x, P[i].z);
        vec3 base = v3_lerp(v3(40, 150, 176), v3(8, 34, 84), clampf(depth / 7.0f, 0, 1));
        if (depth < 0.35f) base = v3_lerp(base, v3(150, 210, 215), 0.35f);     /* icy shallows */
        /* sky reflection + sun glitter */
        base = v3_lerp(base, G.sky_hor, 0.28f);
        float gl = sinf(P[i].x * 0.21f + t * 2.1f) * sinf(P[i].z * 0.17f - t * 1.7f);
        gl = powf(fmaxf(0, gl), 6.0f);
        vec3 sunh = v3_norm(v3(G.sun.x, 0, G.sun.z));
        vec3 tocam = v3_norm(v3(G.cam.x - P[i].x, 0, G.cam.z - P[i].z));
        float align = fmaxf(0, v3_dot(sunh, tocam));
        base = v3_add(base, v3_scale(v3(255, 214, 150), gl * align * align * 1.4f));
        C[i] = base;
    }
    mgs_tri(rt, P[0], P[1], P[2], C[0], C[1], C[2], 1);
    mgs_tri(rt, P[2], P[1], P[3], C[2], C[1], C[3], 1);
}

static void draw_terrain(mgs_rt *rt) {
    plane fr[6];
    m4_frustum(&rt->vp, fr);
    for (int cz = 0; cz < NCH; cz++)
        for (int cx = 0; cx < NCH; cx++) {
            int ci = cz * NCH + cx;
            float x0 = -EXT + cx * CHUNK * CELL, z0 = -EXT + cz * CHUNK * CELL;
            float hs = CHUNK * CELL * 0.71f, y0 = CHMIN[ci], y1 = fmaxf(CHMAX[ci], SEA);
            vec3 ctr = v3(x0 + CHUNK * CELL * 0.5f, (y0 + y1) * 0.5f, z0 + CHUNK * CELL * 0.5f);
            float dx = ctr.x - G.cam.x, dz = ctr.z - G.cam.z, hy = (y1 - y0) * 0.5f;
            if (dx * dx + dz * dz > (FAR + hs) * (FAR + hs)) continue;
            if (!sphere_in_frustum(fr, ctr, sqrtf(hs * hs + hy * hy))) continue;
            /* LOD: far chunks use 2-cell steps */
            int step = (dx * dx + dz * dz > 300.0f * 300.0f) ? 2 : 1;
            for (int j = cz * CHUNK; j < cz * CHUNK + CHUNK; j += step)
                for (int i = cx * CHUNK; i < cx * CHUNK + CHUNK; i += step) {
                    float gx0 = -EXT + i * CELL, gz0 = -EXT + j * CELL;
                    float gx1 = gx0 + CELL * step, gz1 = gz0 + CELL * step;
                    int i1 = i + step, j1 = j + step;
                    int k00 = j * NG + i, k01 = j1 * NG + i, k10 = j * NG + i1, k11 = j1 * NG + i1;
                    float h00 = HGT[k00], h01 = HGT[k01], h10 = HGT[k10], h11 = HGT[k11];
                    float hi = fmaxf(fmaxf(h00, h01), fmaxf(h10, h11));
                    float lo = fminf(fminf(h00, h01), fminf(h10, h11));
                    if (hi > SEA - 0.05f) {
                        vec3 a = v3(gx0, h00, gz0), b = v3(gx0, h01, gz1), c = v3(gx1, h10, gz0), d = v3(gx1, h11, gz1);
                        vec3 na = vnorm_grid(i, j), nb = vnorm_grid(i, j1), nc = vnorm_grid(i1, j), nd = vnorm_grid(i1, j1);
                        vec3 ca = lit(terrain_albedo(k00, na), na, SHD[k00]);
                        vec3 cb = lit(terrain_albedo(k01, nb), nb, SHD[k01]);
                        vec3 cc = lit(terrain_albedo(k10, nc), nc, SHD[k10]);
                        vec3 cd = lit(terrain_albedo(k11, nd), nd, SHD[k11]);
                        mgs_tri(rt, a, b, c, ca, cb, cc, 1);
                        mgs_tri(rt, c, b, d, cc, cb, cd, 1);
                    }
                    if (lo < SEA + 0.05f) draw_water(rt, gx0, gz0);
                }
        }
    /* ocean out to the horizon */
    vec3 deep = v3_lerp(v3(10, 40, 96), G.sky_hor, 0.3f);
    float R = 6000;
    vec3 a = v3(-R, SEA - 0.4f, -R), b = v3(-R, SEA - 0.4f, R), c = v3(R, SEA - 0.4f, -R), d = v3(R, SEA - 0.4f, R);
    mgs_tri_flat(rt, a, b, c, deep, 1);
    mgs_tri_flat(rt, c, b, d, deep, 1);
}

/* ---------------- sky ---------------- */

static void draw_sky(mgs_rt *rt, const mat4 *view) {
    const float *m = view->m;
    vec3 r = v3(m[0], m[4], m[8]), u = v3(m[1], m[5], m[9]), f = v3(-m[2], -m[6], -m[10]);
    float ty = tanf(FOV * 0.5f), tx = ty * rt->w / rt->h;
    vec3 dx = v3_scale(r, 2.0f * tx / rt->w);
    vec3 sunh = v3_norm(v3(G.sun.x, 0, G.sun.z));
    for (int y = 0; y < rt->h; y++) {
        float ny = (1.0f - 2.0f * (y + 0.5f) / rt->h) * ty;
        vec3 d = v3_add(v3_add(f, v3_scale(u, ny)), v3_scale(r, (1.0f / rt->w - 1.0f) * tx));
        uint32_t *row = rt->color + (size_t)y * rt->w;
        for (int x = 0; x < rt->w; x++, d = v3_add(d, dx)) {
            float inv = 1.0f / sqrtf(v3_dot(d, d));
            vec3 dn = v3_scale(d, inv);
            float e = dn.y;
            float up = powf(clampf(e, 0, 1), 0.5f);
            vec3 c = v3_lerp(G.sky_hor, G.sky_top, up);
            if (e < 0) c = v3_lerp(G.sky_hor, v3_scale(G.sky_hor, 0.85f), clampf(-e * 4, 0, 1));
            /* warm glow around the low sun along the horizon */
            float hz = fmaxf(0, (dn.x * sunh.x + dn.z * sunh.z));
            float band = expf(-fabsf(e) * 7.0f) * powf(hz, 3.0f);
            c = v3_lerp(c, G.sky_sun, band * 0.75f);
            float pink = expf(-fabsf(e - 0.08f) * 9.0f) * powf(hz, 6.0f);
            c = v3_lerp(c, v3(250, 150, 170), pink * 0.25f);
            float sd = v3_dot(dn, G.sun);
            if (sd > 0.8f) {
                float g = (sd - 0.8f) * 5.0f;
                c = v3_add(c, v3_scale(v3(255, 200, 140), g * g * g * 0.8f));
            }
            if (sd > 0.99965f) c = v3(255, 246, 222);                 /* the disc */
            else if (sd > 0.9985f) c = v3_lerp(c, v3(255, 236, 200), (sd - 0.9985f) / 0.00115f);
            row[x] = mgs_rgb(c.x, c.y, c.z);
        }
    }
}


/* ---------------- placement ---------------- */

static int on_land(float x, float z) { return gh(x, z) > 1.2f && bil(POOL, x, z) < 0.3f; }
static float ang_diff(float a) { while (a > MGS_PI) a -= 2 * MGS_PI; while (a < -MGS_PI) a += 2 * MGS_PI; return a; }

static void place_actors(void) {
    body *pen = &G.b[0];
    float c = cosf(pen->rot), s = sinf(pen->rot);
    G.start = v3(pen->x - c * pen->sx * 0.62f, 0, pen->z - s * pen->sx * 0.62f);
    for (int k = 0; k < 40 && !on_land(G.start.x, G.start.z); k++) { G.start.x += c * 6; G.start.z += s * 6; }
    G.start.y = gh(G.start.x, G.start.z);
    G.pos = G.start;
    G.yaw = atan2f(G.rookery.x - G.pos.x, G.rookery.z - G.pos.z);

    static const float along[NLOST]  = { -0.30f, -0.05f, 0.18f, 0.38f, 0.05f };
    static const float across[NLOST] = {  0.55f, -0.62f, 0.58f, -0.45f, 0.05f };
    uint32_t r = G.seed ^ 0xABCDu;
    for (int k = 0; k < NLOST; k++) {
        float a = along[k], b = across[k];
        vec3 p = v3(0, 0, 0);
        for (int tries = 0; tries < 30; tries++) {
            p = v3(pen->x + c * a * pen->sx - s * b * pen->sz, 0, pen->z + s * a * pen->sx + c * b * pen->sz);
            if (on_land(p.x, p.z)) break;
            b *= 0.8f;
        }
        p.y = gh(p.x, p.z);
        G.lost[k].p = p;
        G.lost[k].yaw = mgs_randf(&r) * 2 * MGS_PI;
        G.lost[k].phase = mgs_randf(&r) * 6;
        G.lost[k].call_t = 1.0f + mgs_randf(&r) * 3.0f;
        G.lost[k].following = 0;
    }
    G.nf = 0;
    for (int k = 0; k < NCOLONY; k++) {
        float a = mgs_randf(&r) * 2 * MGS_PI, rr = sqrtf(mgs_randf(&r)) * G.rook_r * 0.8f;
        vec3 p = v3(G.rookery.x + cosf(a) * rr, 0, G.rookery.z + sinf(a) * rr);
        p.y = gh(p.x, p.z);
        G.col[k].p = p;
        G.col[k].yaw = mgs_randf(&r) * 2 * MGS_PI;
        G.col[k].phase = mgs_randf(&r) * 6;
    }
    G.trail_head = 0; G.trail_n = 0;
    for (int i = 0; i < NSNOW; i++) {
        G.snow[i].x = G.pos.x + mgs_randr(&r, -45, 45);
        G.snow[i].y = G.pos.y + mgs_randr(&r, 0, 14);
        G.snow[i].z = G.pos.z + mgs_randr(&r, -45, 45);
        G.snow[i].seed = mgs_randf(&r);
    }
    for (int i = 0; i < NSPRAY; i++) G.spray[i].life = 0;
    printf("rookery: start (%.0f, %.0f), rookery (%.0f, %.0f), %d lost penguins\n",
           G.start.x, G.start.z, G.rookery.x, G.rookery.z, NLOST);
}

static void spark_burst(vec3 at, int n, float speed) {
    for (int i = 0; i < n; i++) {
        spark *s = &G.sp[G.nsp++ % NSPARK];
        vec3 d = v3(mgs_randr(&G.rng, -1, 1), mgs_randr(&G.rng, 0.2f, 1.2f), mgs_randr(&G.rng, -1, 1));
        s->p = at; s->v = v3_scale(d, speed * mgs_randr(&G.rng, 0.4f, 1));
        s->life = mgs_randr(&G.rng, 0.6f, 1.4f); s->seed = mgs_randf(&G.rng);
    }
}

static void trail_push(vec3 p) {
    if (G.trail_n > 0) {
        float dx = p.x - G.trail[G.trail_head][0], dz = p.z - G.trail[G.trail_head][1];
        if (dx * dx + dz * dz < 0.16f) return;
        G.trail_head = (G.trail_head + 1) % NTRAIL;
        if (G.trail_n < NTRAIL) G.trail_n++;
    } else G.trail_n = 1;
    G.trail[G.trail_head][0] = p.x; G.trail[G.trail_head][1] = p.z;
}

static void trail_back(float dist, float *ox, float *oz) {
    float acc = 0;
    int idx = G.trail_head;
    for (int k = 0; k + 1 < G.trail_n; k++) {
        int prev = (idx - 1 + NTRAIL) % NTRAIL;
        float dx = G.trail[idx][0] - G.trail[prev][0], dz = G.trail[idx][1] - G.trail[prev][1];
        float l = sqrtf(dx * dx + dz * dz);
        if (acc + l >= dist) {
            float t = l > 1e-4f ? (dist - acc) / l : 0;
            *ox = G.trail[idx][0] - dx * t; *oz = G.trail[idx][1] - dz * t;
            return;
        }
        acc += l; idx = prev;
    }
    *ox = G.trail[idx][0]; *oz = G.trail[idx][1];
}

/* ---------------- game logic ---------------- */

static int init(mgs_app *app, int w, int h) {
    (void)app;
    G.w = w; G.h = h;
    G.rng = 0x5EED1234u;
    G.seed = 20261204u;
    if (getenv("ROOKERY_SEED")) G.seed = (uint32_t)strtoul(getenv("ROOKERY_SEED"), 0, 10);
    G.nohud = getenv("ROOKERY_NOHUD") && atoi(getenv("ROOKERY_NOHUD"));
    lighting();
    gen_world(G.seed);
    place_actors();
    G.proj = m4_perspective(FOV, (float)w / h, 0.1f, 8000.0f);
    G.cam_yaw = G.yaw;
    G.cam = v3(G.pos.x - sinf(G.yaw) * 7, G.pos.y + 3.4f, G.pos.z - cosf(G.yaw) * 7);
    G.look = v3(G.pos.x + sinf(G.yaw) * 6.0f, G.pos.y + 1.4f, G.pos.z + cosf(G.yaw) * 6.0f);
    printf("rookery: %dx%d. Left stick move, RT toboggan, B call, right stick look, Back, Guide or Back+Start quits\n", w, h);
    return 0;
}

static float ground_speed_factor(float x, float z) {
    float b = bil(BLUE, x, z), p = bil(POOL, x, z);
    return 1.0f + 0.25f * b - 0.25f * smoothstepf(0.3f, 0.8f, p);
}

static void update(mgs_app *app, const mgs_input *in, float dt) {
    (void)app;
    G.t += dt;
    float lx = -in->lx, ly = in->ly;     /* camera looks down +Z at yaw 0, so screen-right is -X; invert stick X so left is left */
    int slide_btn = in->rt > 0.3f || (in->held & MGS_A);
    G.autopilot = !in->pad_connected && !in->kbd_connected;

    /* camera orbit with right stick (springs back when released) */
    G.orbit += in->rx * 2.2f * dt;
    if (fabsf(in->rx) < 0.05f) G.orbit -= G.orbit * fminf(1, dt * 1.2f);

    if ((in->pressed & MGS_B) && G.state == S_PLAY) {   /* B: call out - the lost penguins answer */
        G.player_call = 1.0f;
        for (int k = 0; k < NLOST; k++)
            if (!G.lost[k].following) { G.lost[k].called = 1.6f; G.lost[k].call_t = 3.0f; }
    }
    if (G.player_call > 0) G.player_call -= dt;

    /* objective target for the autopilot & compass: nearest lost penguin, then rookery */
    vec3 target = G.rookery; float bdist = 1e30f;
    if (G.nf < NLOST) {
        for (int k = 0; k < NLOST; k++) {
            if (G.lost[k].following) continue;
            float dx = G.lost[k].p.x - G.pos.x, dz = G.lost[k].p.z - G.pos.z;
            float d = dx * dx + dz * dz;
            if (d < bdist) { bdist = d; target = G.lost[k].p; }
        }
    }
    if (G.autopilot && G.state == S_PLAY) {
        float want = atan2f(target.x - G.pos.x, target.z - G.pos.z);
        float diff = ang_diff(want - G.cam_yaw);
        lx = sinf(diff); ly = cosf(diff);
        float td = sqrtf((target.x - G.pos.x) * (target.x - G.pos.x) + (target.z - G.pos.z) * (target.z - G.pos.z));
        slide_btn = td > 70.0f && fmodf(G.t, 9.0f) < 5.5f;
        /* avoid water: if the ground ahead is sea, steer inland (toward peninsula axis) */
        float fx = G.pos.x + sinf(want) * 14, fz = G.pos.z + cosf(want) * 14;
        if (gh(fx, fz) < 0.6f) {
            body *pen = &G.b[0];
            float ax = pen->x - G.pos.x, az = pen->z - G.pos.z;
            float wa = atan2f(ax, az);
            diff = ang_diff(wa - G.cam_yaw);
            lx = sinf(diff); ly = cosf(diff);
        }
    }

    if (G.state == S_PLAY) {
        /* movement relative to camera */
        float mag = sqrtf(lx * lx + ly * ly);
        if (mag > 1) { lx /= mag; ly /= mag; mag = 1; }
        float want_speed = 0;
        if (mag > 0.05f) {
            float want = G.cam_yaw + atan2f(lx, ly);
            float diff = ang_diff(want - G.yaw);
            G.yaw += diff * fminf(1, dt * 6.0f);
            want_speed = mag * (slide_btn ? 11.0f : 4.6f) * ground_speed_factor(G.pos.x, G.pos.z);
        }
        G.slide += ((slide_btn && mag > 0.05f ? 1.0f : 0.0f) - G.slide) * fminf(1, dt * (slide_btn ? 3.0f : 4.0f));

        G.speed += (want_speed - G.speed) * fminf(1, dt * (G.slide > 0.5f ? 2.0f : 6.0f));
        float nx = G.pos.x + sinf(G.yaw) * G.speed * dt, nz = G.pos.z + cosf(G.yaw) * G.speed * dt;
        /* slope: going uphill slows, downhill speeds up toboggan */
        float h0 = gh(G.pos.x, G.pos.z), h1 = gh(nx, nz);
        if (h1 > h0 && G.speed > 0) G.speed *= 1.0f - fminf(0.5f, (h1 - h0) * 0.6f);
        /* stay out of deep water */
        if (h1 < -0.6f) { G.speed *= 0.9f; G.yaw += 1.5f * dt; nx = G.pos.x; nz = G.pos.z; }
        if (nx < -EXT + 4 || nx > EXT - 4 || nz < -EXT + 4 || nz > EXT - 4) { nx = G.pos.x; nz = G.pos.z; }
        G.pos.x = nx; G.pos.z = nz;
        G.pos.y = surface(nx, nz);
        G.waddle += dt * (G.slide > 0.5f ? 2.0f : 7.0f) * clampf(G.speed / 4.0f, 0, 1.6f);
        trail_push(G.pos);

        /* camera follows behind, slowly aligning with heading when moving */
        if (G.speed > 0.5f && fabsf(in->rx) < 0.05f) {
            float d = ang_diff(G.yaw - G.cam_yaw);
            G.cam_yaw += d * fminf(1, dt * 1.4f);
        }

        /* pick up lost penguins */
        for (int k = 0; k < NLOST; k++) {
            penguin *q = &G.lost[k];
            if (q->following) continue;
            float dx = q->p.x - G.pos.x, dz = q->p.z - G.pos.z;
            if (dx * dx + dz * dz < 4.0f * 4.0f) {
                q->following = 1; q->slot = G.nf++;
                spark_burst(v3(q->p.x, q->p.y + 1.0f, q->p.z), 40, 5.0f);
                printf("rookery: found penguin %d/%d\n", G.nf, NLOST);
            }
            /* calling: periodic, more frequent when the player is close */
            q->call_t -= dt;
            if (q->call_t <= 0) {
                q->called = 1.2f;
                float d = sqrtf(dx * dx + dz * dz);
                q->call_t = d < 60 ? 2.2f : 4.5f;
            }
            if (q->called > 0) q->called -= dt;
            q->phase += dt * 2.0f;
            /* turn to face the player when close */
            if (dx * dx + dz * dz < 30 * 30) {
                float want = atan2f(-dx, -dz);
                q->yaw += ang_diff(want - q->yaw) * fminf(1, dt * 2);
            }
        }
        /* followers trace the trail */
        for (int k = 0; k < NLOST; k++) {
            penguin *q = &G.lost[k];
            if (!q->following) continue;
            float tx, tz;
            float back = 3.2f + 1.3f * (q->slot / 2);
            trail_back(back, &tx, &tz);
            {
                float ax, az, bx, bz;
                trail_back(back + 0.6f, &ax, &az);
                trail_back(back - 0.6f > 0 ? back - 0.6f : 0, &bx, &bz);
                float dx = bx - ax, dz = bz - az, l = sqrtf(dx * dx + dz * dz);
                if (l > 1e-3f) {
                    float side = (q->slot & 1) ? 1.15f : -1.15f;
                    tx += -dz / l * side; tz += dx / l * side;
                }
            }
            /* slight side-to-side waddle offset */
            float dx = tx - q->p.x, dz = tz - q->p.z;
            float d = sqrtf(dx * dx + dz * dz);
            float sp = fminf(G.speed + 1.5f, d * 3.0f);
            if (d > 0.05f) {
                q->p.x += dx / d * sp * dt; q->p.z += dz / d * sp * dt;
                float want = atan2f(dx, dz);
                q->yaw += ang_diff(want - q->yaw) * fminf(1, dt * 8);
            }
            q->p.y = surface(q->p.x, q->p.z);
            q->phase += dt * 7.0f * clampf(sp / 4.0f, 0, 1.8f);
        }
        /* reached the rookery with everyone? */
        if (G.nf == NLOST) {
            float dx = G.rookery.x - G.pos.x, dz = G.rookery.z - G.pos.z;
            if (dx * dx + dz * dz < G.rook_r * G.rook_r) {
                G.state = S_FINALE; G.cheer = 0;
                printf("rookery: home! the flock is reunited\n");
                spark_burst(v3(G.pos.x, G.pos.y + 1, G.pos.z), 120, 9);
            }
        }
    } else { /* finale: everyone celebrates, then a new summer day begins */
        G.cheer += dt;
        G.speed *= 0.95f;
        if (((int)(G.cheer * 3)) != ((int)((G.cheer - dt) * 3)))
            spark_burst(v3(G.rookery.x + mgs_randr(&G.rng, -15, 15), G.rookery.y + 1, G.rookery.z + mgs_randr(&G.rng, -15, 15)), 30, 7);
        if (G.cheer > 9.0f) {
            G.state = S_PLAY;
            G.seed = mgs_rand(&G.rng);
            gen_world(G.seed);
            place_actors();
            G.slide = 0; G.speed = 0;
            printf("rookery: a new summer begins (seed %u)\n", G.seed);
        }
    }

    if (getenv("ROOKERY_DEBUG") && ((int)(G.t * 60) % 120) == 0)
        printf("t=%.1f pos=(%.0f,%.0f) h=%.1f pool=%.2f speed=%.1f slide=%.2f nf=%d yaw=%.2f cam=%.2f\n", G.t, G.pos.x, G.pos.z, gh(G.pos.x, G.pos.z), bil(POOL, G.pos.x, G.pos.z), G.speed, G.slide, G.nf, G.yaw, G.cam_yaw);
    /* colony idle animation */
    for (int k = 0; k < NCOLONY; k++) G.col[k].phase += dt * (G.state == S_FINALE ? 6.0f : 1.5f);

    /* camera */
    float cy = G.cam_yaw + G.orbit;
    float dist = 7.0f + G.slide * 1.2f, height = 3.4f;
    if (G.state == S_FINALE) { dist = 18; height = 8; cy += G.cheer * 0.25f; }
    vec3 want = v3(G.pos.x - sinf(cy) * dist, 0, G.pos.z - cosf(cy) * dist);
    want.y = fmaxf(G.pos.y, surface(want.x, want.z)) + height;
    G.cam = v3_lerp(G.cam, want, 1.0f - expf(-dt * 4.0f));
    G.look = v3(G.pos.x + sinf(G.cam_yaw + G.orbit) * 6.0f, G.pos.y + 1.4f, G.pos.z + cosf(G.cam_yaw + G.orbit) * 6.0f);
    /* keep the whole line from the penguin to the camera above the ice */
    for (int k = 1; k <= 6; k++) {
        float t = k / 6.0f;
        float sx = G.look.x + (G.cam.x - G.look.x) * t, sz = G.look.z + (G.cam.z - G.look.z) * t;
        float need = surface(sx, sz) + 1.3f;
        float cy2 = G.look.y + (G.cam.y - G.look.y) * t;
        if (cy2 < need) G.cam.y += (need - cy2) / t;
    }

    /* wind-blown snow: streams low across the ground */
    vec3 wind = v3(7.5f, 0, 3.0f);
    for (int i = 0; i < NSNOW; i++) {
        puff *p = &G.snow[i];
        p->x += (wind.x + sinf(G.t * 1.3f + p->seed * 20) * 1.5f) * dt;
        p->z += (wind.z + cosf(G.t * 1.1f + p->seed * 17) * 1.5f) * dt;
        float gy = surface(p->x, p->z);
        float hgt = 0.15f + p->seed * p->seed * 5.0f;
        p->y += (gy + hgt - p->y) * fminf(1, dt * 2.0f);
        if (p->x > G.cam.x + 45) p->x -= 90; else if (p->x < G.cam.x - 45) p->x += 90;
        if (p->z > G.cam.z + 45) p->z -= 90; else if (p->z < G.cam.z - 45) p->z += 90;
    }
    /* toboggan spray behind the player */
    if (G.slide > 0.4f && G.speed > 3) {
        for (int n = 0; n < 3; n++)
            for (int i = 0; i < NSPRAY; i++) {
                puff *p = &G.spray[i];
                if (p->life > 0) continue;
                p->x = G.pos.x - sinf(G.yaw) * 0.6f + mgs_randr(&G.rng, -0.3f, 0.3f);
                p->z = G.pos.z - cosf(G.yaw) * 0.6f + mgs_randr(&G.rng, -0.3f, 0.3f);
                p->y = G.pos.y + 0.15f;
                p->seed = mgs_randf(&G.rng);
                p->life = 0.5f + p->seed * 0.5f;
                break;
            }
    }
    for (int i = 0; i < NSPRAY; i++) {
        puff *p = &G.spray[i];
        if (p->life <= 0) continue;
        p->life -= dt;
        p->y += dt * 1.2f;
        p->x += (-sinf(G.yaw) * 1.5f + wind.x * 0.3f) * dt;
        p->z += (-cosf(G.yaw) * 1.5f + wind.z * 0.3f) * dt;
    }
    for (int i = 0; i < NSPARK; i++) {
        spark *s = &G.sp[i];
        if (s->life <= 0) continue;
        s->life -= dt;
        s->v.y -= 6 * dt;
        s->p = v3_add(s->p, v3_scale(s->v, dt));
    }
}

/* ---------------- rendering ---------------- */

static void puff_ring(mgs_rt *rt, vec3 at, float t, float life) {
    float k = t / life;
    mgs_point(rt, at, v3(255, 255, 255), 0.4f + 1.4f * k, 0.55f * (1 - k), 0, 1);
}

static void draw_beacon(mgs_rt *rt, vec3 p, vec3 col, float hgt, float alpha) {
    for (int j = 0; j < 14; j++) {
        float y = 1.5f + j * (hgt / 14.0f);
        float a = alpha * (1.0f - j / 15.0f) * (0.75f + 0.25f * sinf(G.t * 3 - j * 0.5f));
        mgs_point(rt, v3(p.x, p.y + y, p.z), col, 2.2f, a, 1, 0);
    }
}

static void render(mgs_app *app, mgs_rt *rt) {
    (void)app;
    mat4 view = m4_look_at(G.cam, G.look, v3(0, 1, 0));
    mgs_rt_camera(rt, &view, &G.proj, G.cam);
    mgs_rt_fog(rt, v3_lerp(G.sky_hor, G.sky_sun, 0.15f), FAR * 0.45f, FAR * 0.98f);
    draw_sky(rt, &view);
    mgs_rt_clear_depth(rt);
    draw_terrain(rt);

    /* penguins */
    pgpose q = {0};
    q.size = 1.15f;
    for (int k = 0; k < NCOLONY; k++) {
        penguin *c = &G.col[k];
        q.p = c->p; q.yaw = c->yaw; q.phase = c->phase; q.size = 1.0f;
        q.speed = G.state == S_FINALE ? 2.0f : 0.3f; q.lie = 0; q.slide = 0;
        blob_shadow(rt, c->p, 0.45f, 3.2f);
        draw_penguin(rt, &q);
    }
    for (int k = 0; k < NLOST; k++) {
        penguin *c = &G.lost[k];
        q.p = c->p; q.yaw = c->yaw; q.phase = c->phase; q.size = 1.05f;
        q.speed = c->following ? 3.5f : 0.3f; q.lie = 0; q.slide = 0;
        blob_shadow(rt, c->p, 0.45f, 3.2f);
        draw_penguin(rt, &q);
        if (!c->following) {
            vec3 head = v3(c->p.x, c->p.y + 1.45f, c->p.z);
            if (c->called > 0) puff_ring(rt, v3_add(head, v3(sinf(c->yaw) * 0.4f, 0.1f + (1.2f - c->called) * 0.8f, cosf(c->yaw) * 0.4f)), 1.2f - c->called, 1.2f);
            /* soft marker so lost friends read at a distance */
            float pulse = 0.6f + 0.4f * sinf(G.t * 2.5f + k);
            mgs_point(rt, v3(c->p.x, c->p.y + 2.6f + 0.2f * sinf(G.t * 2 + k), c->p.z), v3(255, 214, 120), 0.9f, 0.35f * pulse, 1, 0);
        }
    }
    /* player */
    q.p = G.pos; q.yaw = G.yaw; q.phase = G.waddle; q.size = 1.2f;
    q.speed = G.speed; q.slide = G.slide; q.lie = smoothstepf(0.15f, 0.8f, G.slide);
    blob_shadow(rt, G.pos, 0.5f + 0.4f * q.lie, 3.2f);
    draw_penguin(rt, &q);
    if (G.player_call > 0) {
        float k = 1.0f - G.player_call;
        mgs_point(rt, v3(G.pos.x + sinf(G.yaw) * 0.5f, G.pos.y + 1.7f + k * 0.8f, G.pos.z + cosf(G.yaw) * 0.5f),
                  v3(255, 255, 255), 0.4f + 1.2f * k, 0.6f * G.player_call, 0, 1);
    }

    /* beacons for objectives */
    if (G.state == S_PLAY) {
        if (G.nf < NLOST) {
            for (int k = 0; k < NLOST; k++)
                if (!G.lost[k].following) draw_beacon(rt, G.lost[k].p, v3(255, 200, 110), 14, 0.07f);
        } else draw_beacon(rt, G.rookery, v3(140, 230, 255), 40, 0.35f);
    }

    /* wind-blown snow */
    for (int i = 0; i < NSNOW; i++) {
        puff *p = &G.snow[i];
        float dx = p->x - G.cam.x, dz = p->z - G.cam.z, d2 = dx * dx + dz * dz;
        float near = 1.0f - smoothstepf(36.0f, 400.0f, d2);
        mgs_point(rt, v3(p->x, p->y, p->z), v3(255, 255, 255), 0.06f + 0.05f * p->seed, 0.85f * near, 0, 1);
    }
    for (int i = 0; i < NSPRAY; i++) {
        puff *p = &G.spray[i];
        if (p->life <= 0) continue;
        mgs_point(rt, v3(p->x, p->y, p->z), v3(250, 252, 255), 0.35f + (1 - p->life) * 0.8f, clampf(p->life, 0, 1) * 0.7f, 0, 1);
    }
    for (int i = 0; i < NSPARK; i++)
        if (G.sp[i].life > 0)
            mgs_point(rt, G.sp[i].p, v3(255, 226, 150), 0.3f, clampf(G.sp[i].life, 0, 1), 1, 0);

    /* HUD: a little penguin silhouette per friend found */
    if (!G.nohud) {
        int sc = rt->h / 270; if (sc < 1) sc = 1;
        for (int k = 0; k < NLOST; k++) {
            int x = (6 + k * 11) * sc, y = 6 * sc;
            uint32_t body = k < G.nf ? 0x1C1E2A : 0x7A88A0;
            uint32_t belly = k < G.nf ? 0xF6F6F0 : 0xA8B4C6;
            mgs_rect(rt, x + 1 * sc, y, 5 * sc, 8 * sc, body);
            mgs_rect(rt, x + 2 * sc, y + 3 * sc, 3 * sc, 5 * sc, belly);
            mgs_rect(rt, x + 3 * sc, y + 2 * sc, 1 * sc, 1 * sc, 0xF0A030);
        }
        /* rookery marker once all are found */
        if (G.nf == NLOST && G.state == S_PLAY) {
            int x = (6 + NLOST * 11 + 4) * sc, y = 6 * sc;
            mgs_rect(rt, x, y + 3 * sc, 8 * sc, 5 * sc, 0x78D8F0);
            mgs_rect(rt, x + 2 * sc, y, 4 * sc, 3 * sc, 0xA8ECFF);
        }
    }
}

int main(int argc, char **argv) {
    mgs_opts o;
    if (mgs_parse_args(argc, argv, &o)) return 0;
    mgs_app app = { "rookery", init, update, render, 0 };
    return mgs_run(&app, &o);
}
