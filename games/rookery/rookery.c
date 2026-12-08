/* Rookery GL - Rookery on the GPU.
 *
 * The same penguins, the same snowfield, flock and rookery, the same controls as Rookery: the world
 * generation and the whole of the game logic are compiled straight in from games/rookery-sw/rookery.c
 * (its software renderer is linked away). The picture is new: EGL + OpenGL ES 3.1 on the Pi 5's V3D,
 * straight onto DRM/KMS through GBM, rendered small (480x270) and upscaled with nearest-neighbour
 * pixels by the display hardware.
 *
 * Everything is still procedural: no image files, no models. Post-processing, HUD and lighting
 * shaders are shared with Understorey (games/understorey/shaders).
 */
#define main rookery_sw_main
#include "../rookery-sw/rookery.c"
#undef main
#include "gl.h"
#include "input.h"
#include <signal.h>
#include <time.h>
#include <unistd.h>

#define CH   32                          /* cells per terrain draw chunk */
#define NC   (N / CH)

static double now_s(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }

static mat4 m4_ortho(float l, float r, float b, float t, float n, float f) {
    mat4 m = {{0}};
    m.m[0] = 2 / (r - l); m.m[5] = 2 / (t - b); m.m[10] = -2 / (f - n);
    m.m[12] = -(r + l) / (r - l); m.m[13] = -(t + b) / (t - b); m.m[14] = -(f + n) / (f - n); m.m[15] = 1;
    return m;
}
static mat4 m4_inverse(mat4 a) {
    const float *m = a.m; float inv[16];
    inv[0] = m[5]*m[10]*m[15]-m[5]*m[11]*m[14]-m[9]*m[6]*m[15]+m[9]*m[7]*m[14]+m[13]*m[6]*m[11]-m[13]*m[7]*m[10];
    inv[4] = -m[4]*m[10]*m[15]+m[4]*m[11]*m[14]+m[8]*m[6]*m[15]-m[8]*m[7]*m[14]-m[12]*m[6]*m[11]+m[12]*m[7]*m[10];
    inv[8] = m[4]*m[9]*m[15]-m[4]*m[11]*m[13]-m[8]*m[5]*m[15]+m[8]*m[7]*m[13]+m[12]*m[5]*m[11]-m[12]*m[7]*m[9];
    inv[12] = -m[4]*m[9]*m[14]+m[4]*m[10]*m[13]+m[8]*m[5]*m[14]-m[8]*m[6]*m[13]-m[12]*m[5]*m[10]+m[12]*m[6]*m[9];
    inv[1] = -m[1]*m[10]*m[15]+m[1]*m[11]*m[14]+m[9]*m[2]*m[15]-m[9]*m[3]*m[14]-m[13]*m[2]*m[11]+m[13]*m[3]*m[10];
    inv[5] = m[0]*m[10]*m[15]-m[0]*m[11]*m[14]-m[8]*m[2]*m[15]+m[8]*m[3]*m[14]+m[12]*m[2]*m[11]-m[12]*m[3]*m[10];
    inv[9] = -m[0]*m[9]*m[15]+m[0]*m[11]*m[13]+m[8]*m[1]*m[15]-m[8]*m[3]*m[13]-m[12]*m[1]*m[11]+m[12]*m[3]*m[9];
    inv[13] = m[0]*m[9]*m[14]-m[0]*m[10]*m[13]-m[8]*m[1]*m[14]+m[8]*m[2]*m[13]+m[12]*m[1]*m[10]-m[12]*m[2]*m[9];
    inv[2] = m[1]*m[6]*m[15]-m[1]*m[7]*m[14]-m[5]*m[2]*m[15]+m[5]*m[3]*m[14]+m[13]*m[2]*m[7]-m[13]*m[3]*m[6];
    inv[6] = -m[0]*m[6]*m[15]+m[0]*m[7]*m[14]+m[4]*m[2]*m[15]-m[4]*m[3]*m[14]-m[12]*m[2]*m[7]+m[12]*m[3]*m[6];
    inv[10] = m[0]*m[5]*m[15]-m[0]*m[7]*m[13]-m[4]*m[1]*m[15]+m[4]*m[3]*m[13]+m[12]*m[1]*m[7]-m[12]*m[3]*m[5];
    inv[14] = -m[0]*m[5]*m[14]+m[0]*m[6]*m[13]+m[4]*m[1]*m[14]-m[4]*m[2]*m[13]-m[12]*m[1]*m[6]+m[12]*m[2]*m[5];
    inv[3] = -m[1]*m[6]*m[11]+m[1]*m[7]*m[10]+m[5]*m[2]*m[11]-m[5]*m[3]*m[10]-m[9]*m[2]*m[7]+m[9]*m[3]*m[6];
    inv[7] = m[0]*m[6]*m[11]-m[0]*m[7]*m[10]-m[4]*m[2]*m[11]+m[4]*m[3]*m[10]+m[8]*m[2]*m[7]-m[8]*m[3]*m[6];
    inv[11] = -m[0]*m[5]*m[11]+m[0]*m[7]*m[9]+m[4]*m[1]*m[11]-m[4]*m[3]*m[9]-m[8]*m[1]*m[7]+m[8]*m[3]*m[5];
    inv[15] = m[0]*m[5]*m[10]-m[0]*m[6]*m[9]-m[4]*m[1]*m[10]+m[4]*m[2]*m[9]+m[8]*m[1]*m[6]-m[8]*m[2]*m[5];
    float det = m[0] * inv[0] + m[1] * inv[4] + m[2] * inv[8] + m[3] * inv[12];
    mat4 r; det = det != 0 ? 1.0f / det : 0;
    for (int i = 0; i < 16; i++) r.m[i] = inv[i] * det;
    return r;
}

/* ------------------------------------------------------------------ */
/* geometry: the snowfield grid, icebergs beyond it, penguins          */
/* ------------------------------------------------------------------ */
typedef struct { float p[3], n[3], m[2]; } tvert;            /* m: rock, land */
typedef struct { float p[3], n[3], uv[2]; uint8_t c[4]; } svert;

static tvert TV[NG * NG];
static uint32_t TI[N * N * 6];
static float MAPF[NG * NG * 4];                 /* height, sun visibility, meltwater, blue ice */
static float CMN[NC * NC], CMX[NC * NC];
static tvert *BV; static int nbv, cbv;          /* the parts of icebergs beyond the grid */
static uint32_t *BI; static int nbi, cbi;

static void bvert(float x, float y, float z, vec3 n) {
    if (nbv >= cbv) { cbv = cbv ? cbv * 2 : 16384; BV = realloc(BV, sizeof(tvert) * (size_t)cbv); }
    BV[nbv++] = (tvert){ { x, y, z }, { n.x, n.y, n.z }, { 0, 1 } };
}
static float berg_h(const body *b, float x, float z) { return fmaxf(body_height(b, x, z), SEA - 3.0f); }

static void gl_build_world(void) {
    double t0 = now_s();
    for (int j = 0; j <= N; j++)
        for (int i = 0; i <= N; i++) {
            int k = j * NG + i;
            vec3 n = vnorm_grid(i, j);
            TV[k] = (tvert){ { -EXT + i * CELL, HGT[k], -EXT + j * CELL }, { n.x, n.y, n.z }, { ROCK[k], MSK[k] } };
            MAPF[k * 4] = HGT[k]; MAPF[k * 4 + 2] = POOL[k]; MAPF[k * 4 + 3] = BLUE[k];
        }
    {   /* sun visibility for the picture (the software's SHD dims for every sastrugi bump; with a strong
           sun that striped the snow): only occluders well above the ray count, penumbra widening with distance */
        vec3 L = G.sun;
        float hl = sqrtf(L.x * L.x + L.z * L.z), slope = L.y / hl, dxs = L.x / hl, dzs = L.z / hl;
        for (int j = 0; j <= N; j++)
            for (int i = 0; i <= N; i++) {
                float x = -EXT + i * CELL, z = -EXT + j * CELL, h0 = HGT[j * NG + i], occ = 0;
                for (float d = 3.0f; d < 420.0f; d *= 1.1f) {
                    float o = (bil(HGT, x + dxs * d, z + dzs * d) - h0 - slope * d - 0.5f) / (0.6f + d * 0.05f);
                    if (o > occ) occ = o;
                }
                MAPF[(j * NG + i) * 4 + 1] = 1.0f - 0.5f * smoothstepf(0.0f, 1.0f, occ);
            }
    }
    int q = 0;
    for (int cz = 0; cz < NC; cz++)
        for (int cx = 0; cx < NC; cx++) {
            float lo = 1e9f, hi = -1e9f;
            for (int j = cz * CH; j < cz * CH + CH; j++)
                for (int i = cx * CH; i < cx * CH + CH; i++) {
                    uint32_t a = j * NG + i, b = a + NG, c = a + 1, d = b + 1;
                    TI[q++] = a; TI[q++] = b; TI[q++] = c; TI[q++] = c; TI[q++] = b; TI[q++] = d;
                    lo = fminf(lo, HGT[a]); hi = fmaxf(hi, HGT[a]);
                }
            CMN[cz * NC + cx] = fminf(lo, SEA) - 1; CMX[cz * NC + cx] = fmaxf(hi, SEA) + 2;
        }
    /* icebergs that reach past the edge of the grid: same shape function, same 2 m lattice, so they
       join the grid seamlessly; only the cells outside it are added */
    nbv = nbi = 0;
    for (int bi = 3; bi < G.nb; bi++) {
        const body *b = &G.b[bi];
        float r = fmaxf(b->sx, b->sz) * 1.3f;
        int i0 = (int)floorf((b->x - r + EXT) / CELL), i1 = (int)ceilf((b->x + r + EXT) / CELL);
        int j0 = (int)floorf((b->z - r + EXT) / CELL), j1 = (int)ceilf((b->z + r + EXT) / CELL);
        if (i0 >= 0 && j0 >= 0 && i1 <= N && j1 <= N) continue;
        int w = i1 - i0 + 1, base = nbv;
        for (int j = j0; j <= j1; j++)
            for (int i = i0; i <= i1; i++) {
                float x = -EXT + i * CELL, z = -EXT + j * CELL, h = berg_h(b, x, z);
                vec3 n = v3_norm(v3(berg_h(b, x - CELL, z) - berg_h(b, x + CELL, z), 2 * CELL, berg_h(b, x, z - CELL) - berg_h(b, x, z + CELL)));
                bvert(x, h, z, n);
            }
        for (int j = j0; j < j1; j++)
            for (int i = i0; i < i1; i++) {
                if (i >= 0 && j >= 0 && i + 1 <= N && j + 1 <= N) continue;
                uint32_t a = base + (j - j0) * w + (i - i0), bb = a + w, c = a + 1, d = bb + 1;
                if (BV[a].p[1] < SEA - 2.9f && BV[bb].p[1] < SEA - 2.9f && BV[c].p[1] < SEA - 2.9f && BV[d].p[1] < SEA - 2.9f) continue;
                if (nbi + 6 > cbi) { cbi = cbi ? cbi * 2 : 32768; BI = realloc(BI, sizeof(uint32_t) * (size_t)cbi); }
                BI[nbi++] = a; BI[nbi++] = bb; BI[nbi++] = c; BI[nbi++] = c; BI[nbi++] = bb; BI[nbi++] = d;
            }
    }
    printf("rookery: snowfield %u: %d grid tris, %d berg tris beyond the grid, built in %.0f ms\n", G.seed, N * N * 2, nbi / 3, (now_s() - t0) * 1000);
}

/* ---- penguin mesh builder: local space through the software game's own pose transform P() ---- */
typedef struct { vec3 p, n; float u, v; int m; } mv;
#define MAXV 32000
#define MAXI 160000
static mv MV[MAXV]; static int nmv;
static uint32_t MI[MAXI]; static int nmi;
static int pvx(vec3 l, float u, float v, int m) { MV[nmv] = (mv){ P(l.x, l.y, l.z), v3(0, 0, 0), u, v, m }; return nmv++; }
static void mtri(int a, int b, int c) { MI[nmi++] = a; MI[nmi++] = b; MI[nmi++] = c; }
static void mstrip(int base, int nr, int ns, int capA, int capB) {
    for (int r = 0; r + 1 < nr; r++)
        for (int s = 0; s < ns; s++) {
            int a = base + r * ns + s, b = base + r * ns + (s + 1) % ns, c = a + ns, d = b + ns;
            mtri(a, c, b); mtri(b, c, d);
        }
    if (capA >= 0) for (int s = 0; s < ns; s++) mtri(capA, base + s, base + (s + 1) % ns);
    int l = base + (nr - 1) * ns;
    if (capB >= 0) for (int s = 0; s < ns; s++) mtri(capB, l + (s + 1) % ns, l + s);
}
/* tube through centres c[], elliptical section: w along sd, t along nr; v = sin(angle) (+1 = the nr side) */
static void tube(const vec3 *c, const float *w, const float *t, int nst, vec3 sd, vec3 nr, int ns, int m) {
    int a0 = pvx(c[0], 0, 0, m), base = nmv;
    for (int i = 0; i < nst; i++)
        for (int s = 0; s < ns; s++) {
            float a = s * 6.2832f / ns;
            pvx(v3_add(c[i], v3_add(v3_scale(sd, cosf(a) * w[i]), v3_scale(nr, sinf(a) * t[i]))), (float)i / (nst - 1), sinf(a), m);
        }
    int a1 = pvx(c[nst - 1], 1, 0, m);
    mstrip(base, nst, ns, a0, a1);
}
static void blob(vec3 c, float r, int m) {
    enum { LA = 4, LO = 7 };
    int top = pvx(v3(c.x, c.y + r, c.z), 0, 0, m), base = nmv;
    for (int i = 1; i < LA; i++) {
        float t = i * 3.14159f / LA;
        for (int j = 0; j < LO; j++) { float a = j * 6.2832f / LO; pvx(v3(c.x + cosf(a) * sinf(t) * r, c.y + cosf(t) * r, c.z + sinf(a) * sinf(t) * r), 0, 0, m); }
    }
    int bot = pvx(v3(c.x, c.y - r, c.z), 0, 0, m);
    mstrip(base, LA - 1, LO, top, bot);
}

/* Emperor penguin: a closed body with head, eyes with catchlights, a long decurved beak with its orange
   stripe, paddle flippers, feet and a stubby tail. Waddles upright, lies on its belly to toboggan. */
static void pg_build(const pgpose *q, int detail) {
    if (nmv + 700 > MAXV || nmi + 3600 > MAXI) return;
    int v0 = nmv;
    float waddle = sinf(q->phase) * (q->slide > 0.5f ? 0.04f : 0.16f) * clampf(q->speed / 3.0f, 0.2f, 1.0f);
    float lie = q->lie, tilt = waddle * (1 - lie), pitch = lie * 1.35f;
    Q = *q; QC = cosf(q->yaw); QS = sinf(q->yaw); QCT = cosf(tilt); QST = sinf(tilt); QCP = cosf(pitch); QSP = sinf(pitch);
    int ns = detail >= 2 ? 14 : detail == 1 ? 9 : 6;
    /* body, feet to crown */
    static const float by[] = { 0.03f, 0.12f, 0.28f, 0.48f, 0.68f, 0.86f, 0.98f, 1.07f, 1.15f, 1.24f, 1.33f, 1.40f };
    static const float rx[] = { 0.10f, 0.22f, 0.285f, 0.30f, 0.28f, 0.23f, 0.17f, 0.135f, 0.13f, 0.135f, 0.115f, 0.06f };
    static const float rf[] = { 0.10f, 0.23f, 0.30f, 0.32f, 0.30f, 0.25f, 0.18f, 0.14f, 0.13f, 0.14f, 0.12f, 0.06f };
    static const float rb[] = { 0.09f, 0.20f, 0.25f, 0.26f, 0.24f, 0.20f, 0.15f, 0.12f, 0.12f, 0.125f, 0.11f, 0.055f };
    static const float zc[] = { 0.0f, 0.0f, 0.01f, 0.02f, 0.02f, 0.01f, 0.0f, 0.0f, 0.01f, 0.025f, 0.03f, 0.03f };
    int a0 = pvx(v3(0, 0, 0), 0, 1, 1), base = nmv;
    for (int i = 0; i < 12; i++)
        for (int s = 0; s < ns; s++) {
            float a = s * 6.2832f / ns, ca = cosf(a);
            pvx(v3(sinf(a) * rx[i], by[i], zc[i] + ca * (ca > 0 ? rf[i] : rb[i])), by[i] / 1.43f, ca, 1);
        }
    int a1 = pvx(v3(0, 1.43f, 0.03f), 1, -1, 1);
    mstrip(base, 12, ns, a0, a1);
    /* beak: long and slightly decurved */
    {
        vec3 c[5]; static const float w[] = { 0.045f, 0.036f, 0.028f, 0.02f, 0.008f }, t[] = { 0.042f, 0.034f, 0.026f, 0.018f, 0.007f };
        for (int i = 0; i < 5; i++) { float f = i / 4.0f; c[i] = v3(0, 1.255f - 0.03f * f - 0.035f * f * f, 0.12f + 0.29f * f); }
        tube(c, w, t, 5, v3(1, 0, 0), v3(0, 1, 0), detail ? 8 : 4, 3);
    }
    /* flippers: swing while walking, held out and rowing while tobogganing */
    float swing = sinf(q->phase) * 0.35f * (1 - lie) + sinf(q->phase * 1.0f) * 0.45f * lie;
    float spread = 0.16f + 0.05f * fabsf(sinf(q->phase)) * (1 - lie) + 1.05f * lie;
    for (int sd = -1; sd <= 1; sd += 2) {
        vec3 S = v3(sd * 0.25f, 0.88f, 0.02f);
        vec3 D = v3_norm(v3(sd * sinf(spread) * cosf(swing), -cosf(spread) * cosf(swing), -sinf(swing)));
        vec3 Cd = v3_norm(v3_sub(v3(0, 0, 1), v3_scale(D, D.z)));
        vec3 T = v3_scale(v3_cross(D, Cd), (float)-sd);
        static const float w[] = { 0.07f, 0.085f, 0.08f, 0.065f, 0.042f, 0.012f }, t[] = { 0.03f, 0.024f, 0.02f, 0.015f, 0.01f, 0.004f };
        vec3 c[6];
        for (int i = 0; i < 6; i++) { float f = i / 5.0f; c[i] = v3_add(S, v3_add(v3_scale(D, 0.52f * f), v3_scale(T, -0.04f * f * f))); }
        tube(c, w, t, 6, Cd, T, detail ? 8 : 4, 2);
    }
    if (detail) {
        for (int sd = -1; sd <= 1; sd += 2) {       /* eyes */
            blob(v3(sd * 0.092f, 1.31f, 0.11f), 0.021f, 4);
            /* feet: alternate steps; kick behind while tobogganing */
            float st = sinf(q->phase + (sd > 0 ? 0 : MGS_PI)) * 0.12f * clampf(q->speed / 3, 0, 1) * (1 - lie);
            float kick = sinf(q->phase * 2 + (sd > 0 ? 0 : MGS_PI)) * 0.06f * lie;
            vec3 c[3] = { v3(sd * 0.09f, 0.035f, -0.03f + st), v3(sd * 0.105f, 0.03f + kick * 0.5f, 0.07f + st), v3(sd * 0.115f, 0.02f + kick, 0.17f + st) };
            static const float w[] = { 0.045f, 0.06f, 0.035f }, t[] = { 0.025f, 0.018f, 0.008f };
            tube(c, w, t, 3, v3(1, 0, 0), v3(0, 1, 0), 6, 5);
        }
        vec3 c[3] = { v3(0, 0.16f, -0.19f), v3(0, 0.08f, -0.25f), v3(0, 0.02f, -0.29f) };
        static const float w[] = { 0.07f, 0.045f, 0.008f }, t[] = { 0.03f, 0.018f, 0.005f };
        tube(c, w, t, 3, v3(1, 0, 0), v3(0, 1, 0), 6, 1);
    }
    for (int i = nmi - 3; i >= 0 && (int)MI[i] >= v0; i -= 3) {
        mv *a = &MV[MI[i]], *b = &MV[MI[i + 1]], *c = &MV[MI[i + 2]];
        vec3 n = v3_cross(v3_sub(b->p, a->p), v3_sub(c->p, a->p));
        a->n = v3_add(a->n, n); b->n = v3_add(b->n, n); c->n = v3_add(c->n, n);
    }
}

/* ------------------------------------------------------------------ */
/* GPU side                                                            */
/* ------------------------------------------------------------------ */
#include "shaders.h"

typedef struct {
    float vp[16], lvp[16], ivp[16];
    float cam[4], sun[4], suncol[4], amb[4], fog[4], shadow[4], wind[4], res[4], skyt[4], skyh[4], sund[4];
} frame_ubo;

static struct {
    int iw, ih, pw, ph;       /* render size; post-pass (volume/bloom) reference size, MGS_POSTH */
    GLuint P_ter, P_sol, P_solS, P_wat, P_sky, P_vol, P_vblur, P_bri, P_fin, P_flat, P_pts, P_wx;
    GLint u_fin_night, u_flat_screen;
    GLuint ubo;
    GLuint vaoTer, vboTer, iboTer, vaoB, vboB, iboB, vaoG, vboG, iboG, vaoPts, vboPts, vaoEmpty, vaoFlat, vboFlat;
    GLuint texNoise2, texMap;
    GLuint shadowTex, shadowFbo; int shadowSize;
    GLuint volTex, volFbo, vol2Tex, vol2Fbo, sceneTex, depthTex, sceneFbo, b1Tex, b1Fbo, ldrTex, ldrFbo;
    mat4 vp, lvp; plane fr[6];
    long tris, stris; int ndraw;
} R;

static const char *GV = "#version 310 es\n", *GS = "#define SHADOW\n";

static GLuint prog(const char *name, const char *vs, const char *fs, int shadow, int lib, const char *def) {
    const char *v[7], *f[7]; int nv = 0, nf = 0;
    v[nv++] = GV; if (shadow) v[nv++] = GS; if (def) v[nv++] = def; v[nv++] = S_rcommon_glsl; v[nv++] = vs; v[nv] = 0;
    f[nf++] = GV; if (shadow) f[nf++] = GS; if (def) f[nf++] = def; f[nf++] = S_rcommon_glsl;
    if (lib == 1) f[nf++] = S_lightlib_glsl;
    if (lib == 2) f[nf++] = S_post_glsl;
    f[nf++] = fs; f[nf] = 0;
    return mgs_gl_program(name, v, f);
}

static GLuint tex2d(GLenum ifmt, int w, int h, GLenum fmt, GLenum type, GLenum filt, GLenum wrap, const void *data) {
    GLuint t; glGenTextures(1, &t); glBindTexture(GL_TEXTURE_2D, t);
    glTexImage2D(GL_TEXTURE_2D, 0, ifmt, w, h, 0, fmt, type, data);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filt); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filt == GL_LINEAR_MIPMAP_NEAREST ? GL_LINEAR : filt);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrap); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrap);
    return t;
}
static GLuint fbo(GLuint color, GLuint depth) {
    GLuint f; glGenFramebuffers(1, &f); glBindFramebuffer(GL_FRAMEBUFFER, f);
    if (color) glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, color, 0);
    if (depth) glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, depth, 0);
    if (!color) { GLenum none = GL_NONE; glDrawBuffers(1, &none); glReadBuffer(GL_NONE); }
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) { fprintf(stderr, "rookery: framebuffer incomplete\n"); exit(1); }
    return f;
}

/* tileable 2D value-noise fBm, 256^2: borrowed VRAM in place of any texture file */
static float vlat(int x, int y, int p) { x &= p - 1; y &= p - 1; return mgs_hashf(x, y, 777u + (uint32_t)p * 977u); }
static float vnoise(float x, float y, int p) {
    int xi = (int)floorf(x), yi = (int)floorf(y);
    float fx = x - xi, fy = y - yi;
    fx = fx * fx * (3 - 2 * fx); fy = fy * fy * (3 - 2 * fy);
    return lerpf(lerpf(vlat(xi, yi, p), vlat(xi + 1, yi, p), fx), lerpf(vlat(xi, yi + 1, p), vlat(xi + 1, yi + 1, p), fx), fy);
}
static void make_noise(void) {
    enum { S2 = 256 };
    uint8_t *d = malloc(S2 * S2);
    for (int y = 0; y < S2; y++) for (int x = 0; x < S2; x++) {
        float v = 0, w = 0.5f, tw = 0;
        for (int o = 0, p = 8; o < 4; o++, p *= 2, w *= 0.6f) { float s = (float)p / S2; v += w * vnoise(x * s, y * s, p); tw += w; }
        d[y * S2 + x] = (uint8_t)(clampf((v / tw - 0.5f) * 2.1f + 0.5f, 0, 1) * 255);
    }
    R.texNoise2 = tex2d(GL_R8, S2, S2, GL_RED, GL_UNSIGNED_BYTE, GL_LINEAR_MIPMAP_NEAREST, GL_REPEAT, d);
    glGenerateMipmap(GL_TEXTURE_2D);
    free(d);
}

static void attr(int i, int n, GLenum t, int norm, int stride, int off) {
    glEnableVertexAttribArray(i); glVertexAttribPointer(i, n, t, norm, stride, (void *)(size_t)off);
}
static void ter_attribs(void) { attr(0, 3, GL_FLOAT, 0, 32, 0); attr(1, 3, GL_FLOAT, 0, 32, 12); attr(2, 2, GL_FLOAT, 0, 32, 24); }

static void upload_world(void) {
    glBindVertexArray(R.vaoTer);
    glBindBuffer(GL_ARRAY_BUFFER, R.vboTer); glBufferData(GL_ARRAY_BUFFER, sizeof TV, TV, GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, R.iboTer); glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof TI, TI, GL_STATIC_DRAW);
    glBindVertexArray(R.vaoB);
    glBindBuffer(GL_ARRAY_BUFFER, R.vboB); glBufferData(GL_ARRAY_BUFFER, sizeof(tvert) * (size_t)(nbv ? nbv : 1), BV, GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, R.iboB); glBufferData(GL_ELEMENT_ARRAY_BUFFER, 4 * (size_t)(nbi ? nbi : 1), BI, GL_STATIC_DRAW);
    glBindVertexArray(0);
    glBindTexture(GL_TEXTURE_2D, R.texMap); glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, NG, NG, 0, GL_RGBA, GL_FLOAT, MAPF);
}

static void gpu_init(int iw, int ih) {
    R.iw = iw; R.ih = ih;
    R.ph = mgs_env_int("MGS_POSTH", ih); R.pw = iw * R.ph / ih;
    R.P_ter = prog("terrain", S_rterrain_vs, S_rterrain_fs, 0, 1, 0);
    R.P_sol = prog("penguin", S_rsolid_vs, S_rsolid_fs, 0, 1, 0);
    R.P_solS = prog("penguin-shadow", S_rsolid_vs, S_rsolid_fs, 1, 0, 0);
    R.P_wat = prog("sea", S_rwater_vs, S_rwater_fs, 0, 0, 0);
    R.P_sky = prog("sky", S_sky_vs, S_rsky_fs, 0, 0, 0);
    R.P_vol = prog("volume", S_quad_vs, S_rvol_fs, 0, 0, 0);
    R.P_vblur = prog("vblur", S_quad_vs, S_vblur_fs, 0, 2, 0);
    R.P_bri = prog("bright", S_quad_vs, S_bright_fs, 0, 2, 0);
    R.P_fin = prog("final", S_quad_vs, S_final_fs, 0, 2, 0);
    R.P_flat = prog("flat", S_flat_vs, S_flat_fs, 0, 0, 0);
    R.P_pts = prog("glows", S_rpts_vs, S_rpts_fs, 0, 0, 0);
    R.P_wx = prog("snow", S_rpts_vs, S_rpts_fs, 0, 0, "#define LDR\n");
    R.u_fin_night = glGetUniformLocation(R.P_fin, "uNight");
    R.u_flat_screen = glGetUniformLocation(R.P_flat, "uScreen");

    glGenBuffers(1, &R.ubo); glBindBuffer(GL_UNIFORM_BUFFER, R.ubo);
    glBufferData(GL_UNIFORM_BUFFER, sizeof(frame_ubo), 0, GL_DYNAMIC_DRAW);
    glBindBufferBase(GL_UNIFORM_BUFFER, 0, R.ubo);

    glGenVertexArrays(1, &R.vaoTer); glBindVertexArray(R.vaoTer);
    glGenBuffers(1, &R.vboTer); glBindBuffer(GL_ARRAY_BUFFER, R.vboTer); ter_attribs();
    glGenBuffers(1, &R.iboTer);
    glGenVertexArrays(1, &R.vaoB); glBindVertexArray(R.vaoB);
    glGenBuffers(1, &R.vboB); glBindBuffer(GL_ARRAY_BUFFER, R.vboB); ter_attribs();
    glGenBuffers(1, &R.iboB);
    glGenVertexArrays(1, &R.vaoG); glBindVertexArray(R.vaoG);
    glGenBuffers(1, &R.vboG); glBindBuffer(GL_ARRAY_BUFFER, R.vboG);
    attr(0, 3, GL_FLOAT, 0, 36, 0); attr(1, 3, GL_FLOAT, 0, 36, 12); attr(2, 2, GL_FLOAT, 0, 36, 24); attr(3, 4, GL_UNSIGNED_BYTE, 1, 36, 32);
    glGenBuffers(1, &R.iboG); glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, R.iboG);
    glGenVertexArrays(1, &R.vaoPts); glBindVertexArray(R.vaoPts);
    glGenBuffers(1, &R.vboPts); glBindBuffer(GL_ARRAY_BUFFER, R.vboPts);
    attr(0, 4, GL_FLOAT, 0, 32, 0); attr(1, 4, GL_FLOAT, 0, 32, 16);
    glGenVertexArrays(1, &R.vaoFlat); glBindVertexArray(R.vaoFlat);
    glGenBuffers(1, &R.vboFlat); glBindBuffer(GL_ARRAY_BUFFER, R.vboFlat);
    attr(0, 2, GL_FLOAT, 0, 20, 0); attr(1, 3, GL_FLOAT, 0, 20, 8);
    glGenVertexArrays(1, &R.vaoEmpty);
    glBindVertexArray(0);
    make_noise();
    R.texMap = tex2d(GL_RGBA16F, NG, NG, GL_RGBA, GL_FLOAT, GL_LINEAR, GL_CLAMP_TO_EDGE, 0);

    R.shadowSize = mgs_env_int("MGS_SHADOW", 1024);
    R.shadowTex = tex2d(GL_DEPTH_COMPONENT24, R.shadowSize, R.shadowSize, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, GL_LINEAR, GL_CLAMP_TO_EDGE, 0);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
    R.shadowFbo = fbo(0, R.shadowTex);
    GLenum C = GL_CLAMP_TO_EDGE;
    R.sceneTex = tex2d(GL_R11F_G11F_B10F, iw, ih, GL_RGB, GL_HALF_FLOAT, GL_LINEAR, C, 0);
    R.depthTex = tex2d(GL_DEPTH_COMPONENT24, iw, ih, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, GL_NEAREST, C, 0);
    R.sceneFbo = fbo(R.sceneTex, R.depthTex);
    R.volTex = tex2d(GL_RGBA16F, R.pw / 3, R.ph / 3, GL_RGBA, GL_HALF_FLOAT, GL_LINEAR, C, 0); R.volFbo = fbo(R.volTex, 0);
    R.vol2Tex = tex2d(GL_RGBA16F, R.pw / 3, R.ph / 3, GL_RGBA, GL_HALF_FLOAT, GL_LINEAR, C, 0); R.vol2Fbo = fbo(R.vol2Tex, 0);
    R.b1Tex = tex2d(GL_R11F_G11F_B10F, R.pw / 4, R.ph / 4, GL_RGB, GL_HALF_FLOAT, GL_LINEAR, C, 0); R.b1Fbo = fbo(R.b1Tex, 0);
    R.ldrTex = tex2d(GL_RGBA8, iw, ih, GL_RGBA, GL_UNSIGNED_BYTE, GL_NEAREST, C, 0); R.ldrFbo = fbo(R.ldrTex, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

/* ---- points: snow, spray, breath puffs (after tone mapping); markers, beacons, sparks (HDR glows) ---- */
typedef struct { float p[4], c[4]; } pvert;
static pvert *PV; static int npv, cpv;
static void pv(vec3 p, float size, vec3 c, float a) {
    if (npv >= cpv) { cpv = cpv ? cpv * 2 : 8192; PV = realloc(PV, sizeof(pvert) * (size_t)cpv); }
    pvert *v = &PV[npv++];
    v->p[0] = p.x; v->p[1] = p.y; v->p[2] = p.z; v->p[3] = size;
    v->c[0] = c.x; v->c[1] = c.y; v->c[2] = c.z; v->c[3] = a;
}

static float HUDV[32 * 6 * 5]; static int nhud;
static void hud_rect(float x, float y, float w, float h, uint32_t col) {
    float xs[6] = { x, x + w, x, x + w, x + w, x }, ys[6] = { y, y, y + h, y, y + h, y + h };
    for (int i = 0; i < 6 && nhud < 32 * 6; i++, nhud++) {
        float *v = &HUDV[nhud * 5];
        v[0] = xs[i]; v[1] = ys[i]; v[2] = ((col >> 16) & 255) / 255.0f; v[3] = ((col >> 8) & 255) / 255.0f; v[4] = (col & 255) / 255.0f;
    }
}

static vec3 lin(vec3 c) { return v3(powf(c.x / 255.0f, 2.2f), powf(c.y / 255.0f, 2.2f), powf(c.z / 255.0f, 2.2f)); }
static float wrapc(float v, float c, float span) { float d = fmodf(v - c, span); if (d < 0) d += span; return c + d - span * 0.5f; }

static void draw_chunks(void) {
    float cs = CH * CELL;
    for (int cz = 0; cz < NC; cz++)
        for (int cx = 0; cx < NC; cx++) {
            int k = cz * NC + cx;
            float x0 = -EXT + cx * cs, z0 = -EXT + cz * cs, y0 = CMN[k], y1 = CMX[k], hs = cs * 0.71f, hy = (y1 - y0) * 0.5f;
            if (!sphere_in_frustum(R.fr, v3(x0 + cs * 0.5f, (y0 + y1) * 0.5f, z0 + cs * 0.5f), sqrtf(hs * hs + hy * hy))) continue;
            glDrawElements(GL_TRIANGLES, CH * CH * 6, GL_UNSIGNED_INT, (void *)(size_t)(k * CH * CH * 6 * 4));
            R.tris += CH * CH * 2; R.ndraw++;
        }
}

static float g_cam_close;     /* --pg-cam: portrait camera distance (0 = game camera) */
static mat4 g_proj;

static void quad_pass(void) { glBindVertexArray(R.vaoEmpty); glDrawArrays(GL_TRIANGLES, 0, 3); }

static void add_penguin(const pgpose *q, vec3 cam, vec3 ctr, float hb) {
    vec3 c = v3(q->p.x, q->p.y + 0.7f * q->size, q->p.z);
    float dx = c.x - cam.x, dz = c.z - cam.z, d = sqrtf(dx * dx + dz * dz);
    float sx = c.x - ctr.x, sz = c.z - ctr.z;
    int vis = sphere_in_frustum(R.fr, c, 1.2f * q->size), inbox = sx * sx + sz * sz < hb * hb * 1.6f;
    if (!vis && !inbox) return;
    pg_build(q, d < 28 ? 2 : d < 110 ? 1 : 0);
}

static void gl_render(void) {
    R.tris = R.stris = 0; R.ndraw = 0;
    vec3 cam = G.cam, at = G.look;
    if (g_cam_close > 0) {
        vec3 f = v3(sinf(G.yaw), 0, cosf(G.yaw)), r = v3(cosf(G.yaw), 0, -sinf(G.yaw));
        cam = v3_add(G.pos, v3_add(v3_scale(f, g_cam_close), v3_add(v3_scale(r, g_cam_close * 0.55f), v3(0, 1.1f + g_cam_close * 0.12f, 0))));
        at = v3_add(G.pos, v3(0, 0.8f, 0));
    }
    mat4 view = m4_look_at(cam, at, v3(0, 1, 0));
    R.vp = m4_mul(g_proj, view);
    m4_frustum(&R.vp, R.fr);

    vec3 Ld = G.sun;
    vec3 lc = v3_scale(G.sunc, 2.4f);
    vec3 skyh = lin(G.sky_hor), skyt = lin(G.sky_top);
    vec3 amb = v3_add(v3_scale(v3_lerp(skyh, skyt, 0.25f), 0.5f), v3(0.07f, 0.075f, 0.08f));
    vec3 fogc = v3_scale(v3_lerp(skyh, v3(0.9f, 0.85f, 0.8f), 0.15f), 0.8f);

    /* sun shadow map around the player, every frame (penguins cast; the snowfield's own shadows come from
       the precomputed sun visibility); texel-snapped so shadows don't swim */
    float hb = 30.0f;
    vec3 fw = v3_norm(v3(at.x - cam.x, 0, at.z - cam.z));
    vec3 ctr = v3(G.pos.x + fw.x * 8, G.pos.y, G.pos.z + fw.z * 8);
    if (g_cam_close > 0 || G.state == S_FINALE) ctr = G.pos;
    mat4 lview = m4_look_at(v3_add(ctr, v3_scale(Ld, 150)), ctr, v3(0, 1, 0));
    R.lvp = m4_mul(m4_ortho(-hb, hb, -hb, hb, 1.0f, 320.0f), lview);
    {
        vec4 o = m4_xform(&R.lvp, v3(0, 0, 0));
        float half = R.shadowSize * 0.5f;
        R.lvp.m[12] += roundf(o.x * half) / half - o.x; R.lvp.m[13] += roundf(o.y * half) / half - o.y;
    }

    frame_ubo u; memset(&u, 0, sizeof u);
    memcpy(u.vp, R.vp.m, 64); memcpy(u.lvp, R.lvp.m, 64);
    mat4 ivp = m4_inverse(R.vp); memcpy(u.ivp, ivp.m, 64);
    static int fc; fc++;
#define V4(a, x, y, z, w) (a)[0] = (x), (a)[1] = (y), (a)[2] = (z), (a)[3] = (w)
    V4(u.cam, cam.x, cam.y, cam.z, G.t);
    V4(u.sun, Ld.x, Ld.y, Ld.z, 0);
    V4(u.suncol, lc.x, lc.y, lc.z, 1.0f);
    V4(u.amb, amb.x, amb.y, amb.z, 0);
    V4(u.fog, fogc.x, fogc.y, fogc.z, 0.0011f);
    V4(u.shadow, 1.0f / R.shadowSize, hb, (float)(fc % 64), 0);
    V4(u.wind, 7.5f, 3.0f, 0, 0);
    V4(u.res, R.iw, R.ih, g_proj.m[5], EXT);
    V4(u.skyt, G.sky_top.x / 255, G.sky_top.y / 255, G.sky_top.z / 255, 0.8f);
    V4(u.skyh, G.sky_hor.x / 255, G.sky_hor.y / 255, G.sky_hor.z / 255, 0);
    V4(u.sund, Ld.x, Ld.y, Ld.z, 1.0f);
    glBindBuffer(GL_UNIFORM_BUFFER, R.ubo); glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof u, &u);

    /* penguins, rebuilt every frame (waddle, flippers, belly slides) */
    nmv = nmi = 0;
    pgpose q = {0};
    for (int k = 0; k < NCOLONY; k++) {
        penguin *c = &G.col[k];
        q.p = c->p; q.yaw = c->yaw; q.phase = c->phase; q.size = 1.0f;
        q.speed = G.state == S_FINALE ? 2.0f : 0.3f; q.lie = 0; q.slide = 0;
        add_penguin(&q, cam, ctr, hb);
    }
    for (int k = 0; k < NLOST; k++) {
        penguin *c = &G.lost[k];
        q.p = c->p; q.yaw = c->yaw; q.phase = c->phase; q.size = 1.05f;
        q.speed = c->following ? 3.5f : 0.3f; q.lie = 0; q.slide = 0;
        add_penguin(&q, cam, ctr, hb);
    }
    q.p = G.pos; q.yaw = G.yaw; q.phase = G.waddle; q.size = 1.2f;
    q.speed = G.speed; q.slide = G.slide; q.lie = smoothstepf(0.15f, 0.8f, G.slide);
    add_penguin(&q, cam, ctr, hb);
    int ng = nmi;
    if (ng) {
        static svert GVB[MAXV];
        for (int i = 0; i < nmv; i++) {
            mv *m = &MV[i]; vec3 n = v3_norm(m->n);
            GVB[i] = (svert){ { m->p.x, m->p.y, m->p.z }, { n.x, n.y, n.z }, { m->u, m->v }, { 255, 255, 255, (uint8_t)m->m } };
        }
        glBindVertexArray(R.vaoG);
        glBindBuffer(GL_ARRAY_BUFFER, R.vboG); glBufferData(GL_ARRAY_BUFFER, sizeof(svert) * (size_t)nmv, GVB, GL_STREAM_DRAW);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, R.iboG); glBufferData(GL_ELEMENT_ARRAY_BUFFER, 4 * (size_t)nmi, MI, GL_STREAM_DRAW);
    }

    glActiveTexture(GL_TEXTURE7); glBindTexture(GL_TEXTURE_2D, R.texNoise2);
    glActiveTexture(GL_TEXTURE4); glBindTexture(GL_TEXTURE_2D, R.texMap);
    glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, 0);

    mgs_gl_linewidth(R.ih / 270.0f);
    mgs_gl_mark(0);
    /* ---- pass 1: sun shadow map, every frame ---- */
    glDisable(GL_BLEND); glDisable(GL_CULL_FACE);
    glBindFramebuffer(GL_FRAMEBUFFER, R.shadowFbo);
    glViewport(0, 0, R.shadowSize, R.shadowSize);
    glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LESS); glDepthMask(GL_TRUE);
    glClear(GL_DEPTH_BUFFER_BIT);
    glEnable(GL_POLYGON_OFFSET_FILL); glPolygonOffset(2.0f, 4.0f);
    if (ng) { glUseProgram(R.P_solS); glBindVertexArray(R.vaoG); glDrawElements(GL_TRIANGLES, ng, GL_UNSIGNED_INT, 0); R.stris += ng / 3; }
    glDisable(GL_POLYGON_OFFSET_FILL);

    mgs_gl_mark(1);
    /* ---- pass 2: the snowfield, lit per pixel, into a small HDR target ---- */
    glBindFramebuffer(GL_FRAMEBUFFER, R.sceneFbo);
    glViewport(0, 0, R.iw, R.ih);
    glClearColor(0, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, R.shadowTex);
    if (ng) { glUseProgram(R.P_sol); glBindVertexArray(R.vaoG); glDrawElements(GL_TRIANGLES, ng, GL_UNSIGNED_INT, 0); R.tris += ng / 3; R.ndraw++; }
    glUseProgram(R.P_ter);
    glBindVertexArray(R.vaoTer); draw_chunks();
    if (nbi) { glBindVertexArray(R.vaoB); glDrawElements(GL_TRIANGLES, nbi, GL_UNSIGNED_INT, 0); R.tris += nbi / 3; R.ndraw++; }
    /* the sea: one big plane, blended over the seabed by depth */
    glEnable(GL_BLEND); glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glUseProgram(R.P_wat); glBindVertexArray(R.vaoEmpty); glDrawArrays(GL_TRIANGLES, 0, 3);
    glDisable(GL_BLEND);
    glDepthFunc(GL_LEQUAL); glDepthMask(GL_FALSE);
    glUseProgram(R.P_sky); quad_pass();
    glDepthFunc(GL_LESS);

    /* points */
    npv = 0;
    vec3 snowc = v3_add(v3_scale(amb, 0.95f), v3_scale(lc, 0.3f));
    for (int i = 0; i < NSNOW; i++) {         /* snow streaming low across the ground (the game's own drift) */
        puff *p = &G.snow[i];
        float dx = p->x - cam.x, dz = p->z - cam.z, d2 = dx * dx + dz * dz;
        float near = 1.0f - smoothstepf(36.0f, 400.0f, d2);
        if (near > 0.01f) pv(v3(p->x, p->y, p->z), 0.035f + 0.03f * p->seed, snowc, 0.8f * near);
    }
    enum { NFALL = 1100 };                    /* and a light snowfall drifting down on the same wind */
    for (int i = 0; i < NFALL; i++) {
        float h1 = mgs_hashf(i, 1, 77), h2 = mgs_hashf(i, 2, 77), h3 = mgs_hashf(i, 3, 77), h4 = mgs_hashf(i, 4, 77);
        float fall = 0.8f + h4 * 0.7f;
        float x = wrapc(h1 * 64 + G.t * 7.5f * 0.7f + sinf(G.t * 1.1f + i) * 0.4f, cam.x, 64);
        float z = wrapc(h3 * 64 + G.t * 3.0f * 0.7f + cosf(G.t * 0.9f + i) * 0.4f, cam.z, 64);
        float y = wrapc(h2 * 22 - G.t * fall, cam.y + 4, 22);
        pv(v3(x, y, z), 0.04f + 0.03f * h4, snowc, 0.85f);
    }
    for (int i = 0; i < NSPRAY; i++) {
        puff *p = &G.spray[i];
        if (p->life > 0) pv(v3(p->x, p->y, p->z), 0.35f + (1 - p->life) * 0.8f, snowc, clampf(p->life, 0, 1) * 0.7f);
    }
    for (int k = 0; k < NLOST; k++) {         /* the lost penguins' breath-puff calls */
        penguin *c = &G.lost[k];
        if (c->following || c->called <= 0) continue;
        float t = 1.2f - c->called, kk = t / 1.2f;
        vec3 at2 = v3(c->p.x + sinf(c->yaw) * 0.4f, c->p.y + 1.55f + t * 0.8f, c->p.z + cosf(c->yaw) * 0.4f);
        pv(at2, 0.4f + 1.4f * kk, snowc, 0.55f * (1 - kk));
    }
    if (G.player_call > 0) {
        float kk = 1.0f - G.player_call;
        pv(v3(G.pos.x + sinf(G.yaw) * 0.5f, G.pos.y + 1.7f + kk * 0.8f, G.pos.z + cosf(G.yaw) * 0.5f), 0.4f + 1.2f * kk, snowc, 0.6f * G.player_call);
    }
    int nsolid = npv;
    for (int k = 0; k < NLOST; k++) {         /* soft markers so lost friends read at a distance */
        penguin *c = &G.lost[k];
        if (c->following) continue;
        float pulse = 0.6f + 0.4f * sinf(G.t * 2.5f + k);
        pv(v3(c->p.x, c->p.y + 2.6f + 0.2f * sinf(G.t * 2 + k), c->p.z), 0.9f, v3(4.0f, 2.6f, 1.0f), 0.35f * pulse);
    }
    if (G.state == S_PLAY) {                  /* beacons */
        int all = G.nf >= NLOST;
        for (int k = 0; k < (all ? 1 : NLOST); k++) {
            if (!all && G.lost[k].following) continue;
            vec3 p = all ? G.rookery : G.lost[k].p;
            float hgt = all ? 40.0f : 14.0f, al = all ? 0.35f : 0.07f;
            vec3 col = all ? v3(1.4f, 3.6f, 5.0f) : v3(4.0f, 2.6f, 1.2f);
            for (int j = 0; j < 14; j++) {
                float a = al * (1.0f - j / 15.0f) * (0.75f + 0.25f * sinf(G.t * 3 - j * 0.5f));
                pv(v3(p.x, p.y + 1.5f + j * (hgt / 14.0f), p.z), 2.2f, col, a);
            }
        }
    }
    for (int i = 0; i < NSPARK; i++)
        if (G.sp[i].life > 0) pv(G.sp[i].p, 0.3f, v3(4.0f, 3.0f, 1.5f), clampf(G.sp[i].life, 0, 1));
    if (npv) {
        glBindVertexArray(R.vaoPts); glBindBuffer(GL_ARRAY_BUFFER, R.vboPts);
        glBufferData(GL_ARRAY_BUFFER, sizeof(pvert) * (size_t)npv, PV, GL_STREAM_DRAW);
        if (npv > nsolid) { glEnable(GL_BLEND); glUseProgram(R.P_pts); glBlendFunc(GL_ONE, GL_ONE); glDrawArrays(GL_POINTS, nsolid, npv - nsolid); glDisable(GL_BLEND); }
    }
    glDepthMask(GL_TRUE);
    glDisable(GL_DEPTH_TEST);

    mgs_gl_mark(2);
    /* ---- pass 3: polar haze, sun glare and blowing snow at 1/3 res, softened (post shaders shared with Understorey) ---- */
    glActiveTexture(GL_TEXTURE3); glBindTexture(GL_TEXTURE_2D, R.depthTex);
    glViewport(0, 0, R.pw / 3, R.ph / 3);
    glBindFramebuffer(GL_FRAMEBUFFER, R.volFbo);
    glUseProgram(R.P_vol); quad_pass();
    glBindFramebuffer(GL_FRAMEBUFFER, R.vol2Fbo);
    glUseProgram(R.P_vblur);
    glActiveTexture(GL_TEXTURE6); glBindTexture(GL_TEXTURE_2D, R.volTex); quad_pass();
    glBindTexture(GL_TEXTURE_2D, R.vol2Tex);
    mgs_gl_mark(3);
    /* ---- pass 4: bloom at quarter res (ice glare, sparkle, the sun) ---- */
    glViewport(0, 0, R.pw / 4, R.ph / 4);
    glBindFramebuffer(GL_FRAMEBUFFER, R.b1Fbo);
    glUseProgram(R.P_bri);
    glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, R.sceneTex); quad_pass();
    mgs_gl_mark(4);
    /* ---- pass 5: composite + tone map + grade into the LDR target, then snow and the HUD ---- */
    glViewport(0, 0, R.iw, R.ih);
    glBindFramebuffer(GL_FRAMEBUFFER, R.ldrFbo);     /* always the LDR target: GL framebuffers are bottom-up, the scanout is top-down, present() flips */
    glUseProgram(R.P_fin);
    glUniform1f(R.u_fin_night, 0.0f);
    glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, R.sceneTex);
    glActiveTexture(GL_TEXTURE5); glBindTexture(GL_TEXTURE_2D, R.b1Tex);
    quad_pass();
    if (nsolid) {
        glEnable(GL_BLEND); glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        glBindVertexArray(R.vaoPts); glUseProgram(R.P_wx); glDrawArrays(GL_POINTS, 0, nsolid);
        glDisable(GL_BLEND);
    }
    if (!G.nohud) {
        glUseProgram(R.P_flat); glUniform2f(R.u_flat_screen, R.iw, R.ih);
        glBindVertexArray(R.vaoFlat); glBindBuffer(GL_ARRAY_BUFFER, R.vboFlat); nhud = 0;
        float s = R.ih / 270.0f; if (s < 1) s = 1;      /* HUD scales with the render height */
        for (int k = 0; k < NLOST; k++) {
            int x = (6 + k * 11) * s, y = 6 * s;
            hud_rect(x + 1 * s, y, 5 * s, 8 * s, k < G.nf ? 0x1C1E2A : 0x7A88A0);
            hud_rect(x + 2 * s, y + 3 * s, 3 * s, 5 * s, k < G.nf ? 0xF6F6F0 : 0xA8B4C6);
            hud_rect(x + 3 * s, y + 2 * s, 1 * s, 1 * s, 0xF0A030);
        }
        if (G.nf == NLOST && G.state == S_PLAY) {
            int x = (6 + NLOST * 11 + 4) * s, y = 6 * s;
            hud_rect(x, y + 3 * s, 8 * s, 5 * s, 0x78D8F0);
            hud_rect(x + 2 * s, y, 4 * s, 3 * s, 0xA8ECFF);
        }
        glBufferData(GL_ARRAY_BUFFER, sizeof(float) * 5 * nhud, HUDV, GL_STREAM_DRAW);
        glDrawArrays(GL_TRIANGLES, 0, nhud);
    }
}

/* GL framebuffers are bottom-up (row 0 = bottom); a scanout buffer is read top-down (row 0 = top). Drawing
   into the scanout FBO directly would show the picture upside down, so the frame is copied in with a
   vertically flipped blit (the readback path flips on its own, which is why captures never showed it). */
static void present(mgs_gl *g) {
    glBindFramebuffer(GL_READ_FRAMEBUFFER, R.ldrFbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, mgs_gl_target(g));
    glViewport(0, 0, g->w, g->h);
    int s = g->h / R.ih; if (s < 1) s = 1;
    if (R.iw * s > g->w) s = g->w / R.iw;
    int ox = (g->w - R.iw * s) / 2, oy = (g->h - R.ih * s) / 2;
    if (ox || oy || R.iw * s != g->w || R.ih * s != g->h) { glClearColor(0, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT); }
    glBlitFramebuffer(0, 0, R.iw, R.ih, ox, oy + R.ih * s, ox + R.iw * s, oy, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    mgs_gl_swap(g);
}

static uint8_t *read_frame(void) {
    static uint8_t *rgba, *rgb;
    if (!rgba) { rgba = malloc((size_t)R.iw * R.ih * 4); rgb = malloc((size_t)R.iw * R.ih * 3); }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, R.ldrFbo);
    glReadPixels(0, 0, R.iw, R.ih, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    for (int y = 0; y < R.ih; y++) {
        const uint8_t *s = rgba + (size_t)(R.ih - 1 - y) * R.iw * 4;
        uint8_t *d = rgb + (size_t)y * R.iw * 3;
        for (int x = 0; x < R.iw; x++) { d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; d += 3; s += 4; }
    }
    return rgb;
}

static volatile sig_atomic_t g_quit;
#ifdef ROOKERY_SOUND
#include "sound.c"
static FILE *g_wav; static long g_wavn;
static void wav_hdr(FILE *f, long frames) {
    uint32_t db = (uint32_t)frames * 4, h[11] = { 0x46464952u, 36 + db, 0x45564157u, 0x20746d66u, 16, 0x00020001u, MGS_SR, MGS_SR * 4, 0x00100004u, 0x61746164u, db };
    fseek(f, 0, SEEK_SET); fwrite(h, 4, 11, f);
}
static void snd_step(void) {
    snd_frame();
    if (g_wav) { int16_t b[800 * 2]; mgs_audio_render(b, 800); fwrite(b, 4, 800, g_wav); g_wavn += 800; }
}
#else
static void snd_step(void) {}
#endif
static void on_quit(int s) { (void)s; g_quit = 1; }
static void on_crash(int s) { mgs_gl_emergency(); signal(s, SIG_DFL); raise(s); }

int main(int argc, char **argv) {
    mgs_gl_set_default_res(960, 540);      /* built-in render size (MGS_RES overrides; --height restores the old 270-line behaviour) */
    int headless = 0, ih = 270, shot_frame = 120, burst = 1, bench = 0, hold = 0, stick = 0, slide = 0;
    float stick_x = 0;
    double seconds = 0; const char *shot = 0, *rawp = 0;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : 0;
        if (!strcmp(a, "--headless")) headless = 1;
        else if (!strcmp(a, "--height") && v) { ih = atoi(v); mgs_gl_set_default_res(0, 0); i++; }
        else if (!strcmp(a, "--seconds") && v) { seconds = atof(v); i++; }
        else if (!strcmp(a, "--shot") && v) { shot = v; i++; }
        else if (!strcmp(a, "--shot-frame") && v) { shot_frame = atoi(v); i++; }
        else if (!strcmp(a, "--burst") && v) { burst = atoi(v); i++; }
        else if (!strcmp(a, "--raw") && v) { rawp = v; i++; }
        else if (!strcmp(a, "--bench")) bench = 1;
        else if (!strcmp(a, "--hold")) hold = 1;
        else if (!strcmp(a, "--pg-cam") && v) { g_cam_close = (float)atof(v); i++; }
        else if (!strcmp(a, "--stick") && v) { stick = 1; stick_x = (float)atof(v); i++; }
        else if (!strcmp(a, "--slide")) slide = 1;
#ifdef ROOKERY_SOUND
        else if (!strcmp(a, "--wav") && v) { g_wav = fopen(v, "wb"); if (g_wav) wav_hdr(g_wav, 0); i++; }
#endif
        else if (!strcmp(a, "--help") || !strcmp(a, "-h")) {
            printf("usage: %s [--headless] [--seconds S] [--shot out.ppm|DIR] [--shot-frame N] [--burst K]\n"
                   "          [--height H] (MGS_RES=WxH, MGS_SHADOW=N, MGS_POSTH=N override the defaults) [--raw out.rgb] [--wav out.wav] [--bench] [--pg-cam DIST] [--stick LX [--slide]]\n", argv[0]);
            return 0;
        }
    }
    signal(SIGINT, on_quit); signal(SIGTERM, on_quit); signal(SIGHUP, on_quit);
    signal(SIGSEGV, on_crash); signal(SIGABRT, on_crash); signal(SIGFPE, on_crash);
    setvbuf(stdout, 0, _IOLBF, 0);

    mgs_gl g;
    int ew = 0, eh = 0, envres = mgs_gl_env_res(&ew, &eh);      /* MGS_RES=WxH overrides --height */
    if (envres) ih = eh;
    if (mgs_gl_open(&g, headless, ih)) return 1;
    int iw = ih * 16 / 9;
    if (!headless && g.h > 0) iw = (int)((float)ih * g.w / g.h + 0.5f) & ~1;
    if (headless && envres) iw = ew;
    init(0, iw, ih);
    g_proj = m4_perspective(FOV, (float)iw / ih, 0.1f, 3200.0f);
    gl_build_world();
    gpu_init(iw, ih);
    upload_world();
    printf("rookery: %dx%d -> %dx%d\n", iw, ih, headless ? iw : g.w, headless ? ih : g.h);

    mgs_input in; memset(&in, 0, sizeof in);
    if (!headless) mgs_input_init(&in);
#ifdef ROOKERY_SOUND
    if (!headless || g_wav) snd_start(!headless);
    printf("rookery: procedural sound %s (Start toggles mute; MGS_VOLUME=0..4, MGS_MUTE=1)\n", SG.on ? "on" : "off");
    float autocall = getenv("ROOKERY_AUTOCALL") ? (float)atof(getenv("ROOKERY_AUTOCALL")) : 0;   /* test: press B every N s */
    long ticks = 0;
#endif
    FILE *raw = rawp ? fopen(rawp, "wb") : 0;
    uint32_t seed_seen = G.seed;
    const double DT = 1.0 / 60.0;
    { long sk = mgs_env_int("MGS_SKIP", 0); mgs_input z; memset(&z, 0, sizeof z); for (long i = 0; i < sk; i++) update(0, &z, (float)DT); }
#ifdef ROOKERY_SOUND
    if (SG.on) snd_sync();
#endif
    double start = now_s(), prev = start, acc = 0, stat_t = start, rsum = 0, rmax = 0;
    long frame = 0, sframes = 0, tri_sum = 0, stri_sum = 0;
    while (!g_quit && !in.quit) {
        double now = now_s();
        if (headless) acc += DT;
        else { double d = now - prev; acc += d > 0.25 ? 0.25 : d; }
        prev = now;
        if (!headless) mgs_input_poll(&in, now);
        if (stick) { in.lx = stick_x; in.ly = 0; in.pad_connected = 1; in.rt = slide; }     /* test: hold the left stick (and RT) */
        int stepped = 0;
        if (hold && shot && frame > shot_frame) acc = 0;
#ifdef ROOKERY_SOUND
        if (autocall > 0 && acc >= DT && (ticks += 1) % (long)(autocall * 60) == 0) in.pressed |= MGS_B;
        if (in.pressed & MGS_START) mgs_audio_toggle_mute();
#endif
        while (acc >= DT) { update(0, &in, (float)DT); snd_step(); acc -= DT; stepped = 1; }
        if (stepped) mgs_input_clear_pressed(&in);
        if (G.seed != seed_seen) {        /* a new summer: upload the new snowfield */
            seed_seen = G.seed;
            gl_build_world(); upload_world();
            prev = now_s(); acc = 0;
        }
        double r0 = now_s();
        gl_render(); mgs_gl_mark(5);
        if (bench) glFinish();
        double rms = (now_s() - r0) * 1000;
        rsum += rms; if (rms > rmax) rmax = rms;
        tri_sum += R.tris; stri_sum += R.stris;
        if (stick) {      /* screen-space motion of the penguin this frame, under this frame's view */
            static vec3 pp; vec4 c = m4_xform(&R.vp, G.pos), c0 = m4_xform(&R.vp, pp);
            if (frame && frame % 10 == 0)
                printf("stick: frame %ld lx %+.1f penguin at x %.1f moved %+.2f px on screen (%s)\n", frame, stick_x, (c.x / c.w * 0.5f + 0.5f) * iw,
                       (c.x / c.w - c0.x / c0.w) * 0.5f * iw, c.x / c.w < c0.x / c0.w ? "left" : "right");
            pp = G.pos;
        }
        if (shot) {
            size_t len = strlen(shot);
            int ppm = len > 4 && !strcmp(shot + len - 4, ".ppm");
            if (ppm ? frame == shot_frame : (frame >= shot_frame && frame < shot_frame + burst)) {
                char path[512];
                if (ppm) snprintf(path, sizeof path, "%s", shot);
                else snprintf(path, sizeof path, "%s/frame_%05ld.ppm", shot, frame);
                FILE *f = fopen(path, "wb");
                if (f) { fprintf(f, "P6\n%d %d\n255\n", iw, ih); fwrite(read_frame(), 3, (size_t)iw * ih, f); fclose(f); printf("screenshot: %s (frame %ld)\n", path, frame); }
            }
        }
        if (raw) fwrite(read_frame(), 3, (size_t)iw * ih, raw);
        if (!headless) present(&g);
        mgs_gl_tick();
        frame++; sframes++;
        double t = now_s();
        if (t - stat_t >= 2.0) {
            printf("rookery: %.1f fps, cpu+submit %.2f ms avg / %.2f max, %ld tris (+%ld shadow), %d draws, found %d/%d, pad %s\n",
                   sframes / (t - stat_t), rsum / sframes, rmax, tri_sum / sframes, stri_sum / sframes, R.ndraw, G.nf, NLOST,
                   in.pad_connected ? in.pad_name : "none (demo autopilot)");
            stat_t = t; sframes = 0; rsum = rmax = 0; tri_sum = stri_sum = 0;
        }
        double elapsed = headless ? frame * DT : t - start;
        if (seconds > 0 && elapsed >= seconds) break;
    }
    double wall = now_s() - start;
    printf("rookery: %ld frames in %.1f s (%.1f fps)\n", frame, wall, frame / wall);
    if (raw) fclose(raw);
#ifdef ROOKERY_SOUND
    mgs_audio_close();
    if (g_wav) { wav_hdr(g_wav, g_wavn); fclose(g_wav); printf("rookery: wrote %.1f s of audio\n", g_wavn / (double)MGS_SR); }
#endif
    if (!headless) mgs_input_close(&in);
    mgs_gl_flipstats(); mgs_gl_close(&g);
    return 0;
}
