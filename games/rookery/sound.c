/* sound.c - Rookery's procedural soundscape (compiled in with -DROOKERY_SOUND).
 * No samples: every sound is built from engine/audio.c voices at run time.
 *   feet     : soft pat + claw tap on every waddle step (glassy tick on bare blue
 *              ice, a dry crunch and the odd cold-snow squeak on snow, a wet splat
 *              in the meltwater pools); followers patter along behind, quieter
 *   whoosh   : belly-flop thump and rush when you dive onto your front, then a
 *              continuous slide hiss whose pitch, brightness and grit follow the
 *              speed and the surface (smooth on ice, gritty on snow, slushy and
 *              bubbling through pools), and a scramble back onto your feet
 *   penguins : brassy two-voice honks (a penguin's syrinx sings two notes at
 *              once, so a second detuned voice beats against the first). Your
 *              call (B) is a long head-up display; each straggler has its own
 *              voice and answers; followers chat now and then; reunions get an
 *              excited duet; the rookery murmurs with adults and peeping chicks
 *              (it gets louder as you near home, a guide by ear) and erupts in
 *              the finale
 *   backdrop : gentle polar wind with a soft wandering whistle in the gusts, and
 *              a slow sea swell near the shore.
 * snd_frame() runs on the game thread (cheap: detects events, posts them);
 * everything else runs on the audio thread. */
#include "audio.h"

enum { E_FOOT = 1, E_FFOOT, E_CALL, E_PCALL, E_FOUND, E_FLOP, E_UP, E_HOME };
enum { C_PX, C_PY, C_PZ, C_SPEED, C_SLIDE, C_ICE, C_POOL, C_SEA, C_RX, C_RY, C_RZ, C_RR, C_HOME };

/* ---------------- audio thread ---------------- */
static float S_p[3], S_t, S_speed, S_slide, S_ice, S_pool, S_sea, S_home, S_colt = 0.5f, S_bubt;
static float S_gust = 0.4f, S_gustw = 0.4f, S_gustt;
static mgs_voice *nv(float x, float y, float z) { mgs_voice *v = mgs_voice_new(); v->spatial = 1; v->x = x; v->y = y; v->z = z; return v; }
static mgs_voice *nz(float x, float y, float z, int src, float f0, float f1, float q, float dur, float amp, float d) {
    mgs_voice *v = nv(x, y, z);
    v->src = src; v->filt = MGS_F_BP; v->f0 = f0; v->f1 = f1; v->q = q; v->dens = 1400;
    v->dur = dur; v->att = dur * 0.12f; v->rel = dur * 0.55f; v->amp = amp; v->delay = d; v->rev = 0.05f;
    return v;
}
static mgs_voice *tone(float x, float y, float z, float f0, float f1, float dur, float amp, float d) {
    mgs_voice *v = nv(x, y, z);
    v->src = MGS_OSC; v->f0 = f0; v->f1 = f1; v->dur = dur; v->att = 0.003f; v->rel = dur * 0.5f; v->amp = amp; v->delay = d; v->rev = 0.04f;
    return v;
}

/* one footfall at (x,y,z) */
static void s_foot(float x, float y, float z, float a, float ice, float pool, float d) {
    a *= mgs_arange(0.75f, 1);
    mgs_voice *v = tone(x, y, z, mgs_arange(150, 190), 95, 0.07f, a * 0.5f, d);   /* body weight: a low pat */
    v->decay = 24; v->h2 = 0.3f;
    if (pool > 0.45f) {                                                         /* meltwater: wet splat + a bubble */
        nz(x, y, z, MGS_NOISE, mgs_arange(500, 800), 1500, 1.4f, 0.12f, a * 0.55f * pool, d);
        if (mgs_arand() < 0.6f) tone(x, y, z, mgs_arange(480, 650), 1100, 0.045f, a * 0.14f, d + mgs_arange(0.03f, 0.09f))->rev = 0.1f;
        return;
    }
    v = nz(x, y, z, MGS_NOISE, 0, 0, 3 + 4 * ice, 0.014f, a * (0.3f + 0.4f * ice), d + 0.004f);   /* claws: the tap */
    v->f0 = v->f1 = mgs_arange(2800, 4400); v->att = 0.001f; v->rel = 0.01f; v->rev = 0.08f;
    if (ice > 0.2f) {                                                           /* hard ice rings, just a little */
        v = tone(x, y, z, 0, 0, 0.07f, a * 0.06f * ice, d + 0.004f);
        v->f0 = v->f1 = mgs_arange(1900, 2900); v->att = 0.001f; v->decay = 55; v->fmr = 2.76f; v->fmi = 0.7f; v->fmdecay = 45; v->rev = 0.18f;
    }
    float snow = 1 - ice;
    if (snow > 0.15f) {                                                         /* snow: crunch, sometimes a squeak */
        v = nz(x, y, z, MGS_DUST, mgs_arange(1500, 3000), 0, 1.5f, mgs_arange(0.05f, 0.09f), a * 0.3f * snow, d);
        v->f1 = v->f0 * mgs_arange(0.7f, 1.1f);
        if (mgs_arand() < 0.15f) { v = tone(x, y, z, mgs_arange(900, 1300), 1500, 0.05f, a * 0.05f * snow, d + 0.01f); v->att = 0.01f; v->nz = 0.6f; v->h2 = 0.5f; }
    }
}

/* one honk: brassy FM tone plus a second detuned voice beating against it, a hoarse edge */
static void honk(float x, float y, float z, float f, float dur, float amp, float bend, float d) {
    float lx, ly, lz; mgs_audio_listener_pos(&lx, &ly, &lz);       /* never right in the ear: keep calls >= 5 m away */
    float dx = x - lx, dz = z - lz, r = sqrtf(dx * dx + dz * dz);
    if (r < 5) { if (r < 0.01f) { dx = 1; r = 1; } x = lx + dx / r * 5; z = lz + dz / r * 5; }
    for (int s = 0; s < 2; s++) {
        mgs_voice *v = nv(x, y, z);
        v->src = MGS_OSC; v->f0 = f * (s ? 1.065f : 1); v->f1 = v->f0 * bend; v->curve = 0.7f;
        v->dur = dur; v->att = fminf(0.035f, dur * 0.25f); v->rel = dur * 0.45f;
        v->fmr = 1; v->fmi = s ? 0.5f : mgs_arange(0.7f, 1.0f); v->h2 = 0.35f; v->nz = s ? 0.14f : 0.07f;
        v->vibf = mgs_arange(5, 8); v->vibd = 0.02f; v->amp = amp * (s ? 0.45f : 1); v->delay = d; v->rev = 0.22f;
    }
}
/* contact call: a few short honks, the last longer and falling */
static float s_call(float x, float y, float z, float f, float amp, int n, float d) {
    for (int i = 0; i < n; i++) {
        int last = i == n - 1;
        float dur = last ? mgs_arange(0.32f, 0.45f) : mgs_arange(0.14f, 0.22f);
        honk(x, y, z, f * mgs_arange(0.98f, 1.03f) * (last ? 1.04f : 1), dur, amp, last ? 0.82f : 0.95f, d);
        d += dur + mgs_arange(0.05f, 0.1f);
    }
    return d;
}
/* the player's display call: an in-breath, then honks that grow longer and higher */
static void s_display(float x, float y, float z, float amp) {
    mgs_voice *v = nz(x, y, z, MGS_NOISE, 900, 1300, 1.8f, 0.22f, amp * 0.25f, 0);
    v->att = 0.08f; v->rel = 0.1f;
    int n = 4 + (int)(mgs_arand() * 3); float d = 0.28f, f = 330;
    for (int i = 0; i < n; i++) {
        float dur = 0.12f + 0.07f * i;
        honk(x, y, z, f, dur, amp, i == n - 1 ? 0.8f : 0.96f, d);
        d += dur + 0.06f; f *= 1.025f;
    }
}
static void s_peep(float x, float y, float z, float amp) {
    int n = 1 + (int)(mgs_arand() * 3); float d = 0, f = mgs_arange(2200, 2900);
    for (int i = 0; i < n; i++) {
        mgs_voice *v = tone(x, y, z, f, f * mgs_arange(1.1f, 1.3f), mgs_arange(0.07f, 0.11f), amp, d);
        v->att = 0.012f; v->h2 = 0.12f; v->vibf = 14; v->vibd = 0.015f; v->rev = 0.25f;
        d += mgs_arange(0.12f, 0.18f);
    }
}
static void s_whoosh(float amp, float f0, float f1, float dur, float d) {
    mgs_voice *v = nz(S_p[0], S_p[1] + 0.2f, S_p[2], MGS_NOISE, f0, f1, 0.9f, dur, amp, d);
    v->att = dur * 0.25f; v->rel = dur * 0.6f; v->curve = 0.6f; v->rev = 0.1f;
}
static void s_colony_voice(float amp) {
    float a = mgs_arand() * 6.2832f, r = sqrtf(mgs_arand()) * mgs_audio_ctl(C_RR) * 0.7f;
    float x = mgs_audio_ctl(C_RX) + cosf(a) * r, y = mgs_audio_ctl(C_RY) + 1, z = mgs_audio_ctl(C_RZ) + sinf(a) * r;
    if (mgs_arand() < 0.35f) s_peep(x, y - 0.6f, z, amp * 0.4f);
    else s_call(x, y, z, mgs_arange(330, 560), amp, 2 + (int)(mgs_arand() * 3), 0);
}

static void snd_event(const mgs_aevent *e) {
    float x = e->x, y = e->y, z = e->z;
#ifdef SND_TRACE
    { float lx, ly, lz; mgs_audio_listener_pos(&lx, &ly, &lz); if (e->type != E_FOOT && e->type != E_FFOOT) printf("ev %.2f type %d a %.2f b %.2f dist %.1f\n", S_t, e->type, e->a, e->b, sqrtf((x-lx)*(x-lx)+(z-lz)*(z-lz))); }
#endif
    switch (e->type) {
    case E_FOOT:  s_foot(x, y, z, 0.9f * e->a, S_ice, S_pool, 0); break;
    case E_FFOOT: s_foot(x, y, z, 0.5f, e->a, e->b, mgs_arange(0, 0.02f)); break;
    case E_CALL: {                                   /* a straggler (k = a): its own voice */
        float f = 400 + 45 * e->a;
        if (e->b > 1.5f) s_call(x, y, z, f, 0.5f, 1 + (int)(mgs_arand() * 2), 0);              /* follower chatter */
        else s_call(x, y, z, f, e->b > 0.5f ? 0.9f : 0.8f, e->b > 0.5f ? 4 : 2 + (int)(mgs_arand() * 2),
                    e->b > 0.5f ? mgs_arange(0.9f, 1.8f) : 0);                                 /* answer, or contact */
        break; }
    case E_PCALL: s_display(x, y, z, 0.5f); break;
    case E_FOUND: {                                  /* reunion: an excited duet */
        float d = s_call(x, y, z, 400 + 45 * e->a, 0.6f, 3, 0.05f);
        s_call(S_p[0], S_p[1] + 1, S_p[2], 340, 0.5f, 2, 0.25f);
        s_peep(x, y, z, 0.25f); (void)d;
        break; }
    case E_FLOP:                                     /* dive onto the belly */
        tone(S_p[0], S_p[1], S_p[2], 110, 60, 0.12f, 0.6f, 0)->decay = 14;
        s_whoosh(0.7f * e->a, 2400, 700, 0.42f, 0);
        nz(S_p[0], S_p[1], S_p[2], MGS_DUST, 2500, 1800, 1.2f, 0.18f, 0.35f, 0.02f);
        break;
    case E_UP:                                       /* scramble back onto the feet */
        for (int i = 0; i < 3; i++) s_foot(S_p[0] + mgs_arange(-.2f, .2f), S_p[1], S_p[2] + mgs_arange(-.2f, .2f), 0.6f, S_ice, S_pool, i * mgs_arange(0.08f, 0.12f));
        s_whoosh(0.25f, 900, 1400, 0.18f, 0);
        break;
    case E_HOME:                                     /* the rookery erupts */
        for (int i = 0; i < 14; i++) {
            float a = mgs_arand() * 6.2832f, r = mgs_arange(2, 12);
            s_call(x + cosf(a) * r, y + 1, z + sinf(a) * r, mgs_arange(330, 600), 0.3f, 2 + (int)(mgs_arand() * 3), mgs_arange(0, 2.5f));
        }
        break;
    }
}

static void snd_tick(float dt) {
    S_t += dt;
    S_p[0] = mgs_audio_ctl(C_PX); S_p[1] = mgs_audio_ctl(C_PY); S_p[2] = mgs_audio_ctl(C_PZ);
    S_speed = mgs_audio_ctl(C_SPEED); S_slide = mgs_audio_ctl(C_SLIDE); S_ice = mgs_audio_ctl(C_ICE);
    S_pool = mgs_audio_ctl(C_POOL); S_sea = mgs_audio_ctl(C_SEA);
    S_home += (mgs_audio_ctl(C_HOME) - S_home) * fminf(1, dt * 0.5f);
    /* the colony murmurs (only voiced when within earshot) */
    S_colt -= dt;
    if (S_colt <= 0) {
        float lx, ly, lz; mgs_audio_listener_pos(&lx, &ly, &lz);
        float dx = mgs_audio_ctl(C_RX) - lx, dz = mgs_audio_ctl(C_RZ) - lz;
        if (dx * dx + dz * dz < 260.0f * 260.0f) s_colony_voice(0.3f);
        S_colt = mgs_arange(0.4f, 2.0f) / (1 + 1.5f * S_home);
    }
    /* slush bubbles under a sliding belly */
    S_bubt -= dt;
    if (S_bubt <= 0) {
        if (S_slide > 0.5f && S_pool > 0.3f && S_speed > 1.5f) {
            mgs_voice *v = tone(S_p[0] + mgs_arange(-.3f, .3f), S_p[1], S_p[2] + mgs_arange(-.3f, .3f), mgs_arange(350, 700), 0, 0.05f, 0.12f * S_pool, 0);
            v->f1 = v->f0 * mgs_arange(1.6f, 2.2f); v->curve = 0.5f; v->rev = 0.1f;
        }
        S_bubt = mgs_arange(0.04f, 0.16f);
    }
    S_gustt -= dt;
    if (S_gustt <= 0) { S_gustw = mgs_arange(0.15f, 1); S_gustt = mgs_arange(2, 7); }
    S_gust += (S_gustw - S_gust) * fminf(1, dt * 0.35f);
}

/* beds: polar wind (low roar + a soft wandering whistle in gusts), slide hiss, sea swell */
static uint32_t WR = 0x2545F491u;
static float W[2][3], WS[2][2], BS[2][2], SEA_[2][2], CK[2], g_lev, g_fc = 600;
static inline void svf(float *s, float x, float g, float k, float *bp) {
    float a1 = 1 / (1 + g * (g + k)), a2 = g * a1, v3 = x - s[1], v1 = a1 * s[0] + a2 * v3, v2 = s[1] + g * v1;
    s[0] = 2 * v1 - s[0]; s[1] = 2 * v2 - s[1]; *bp = v1 * k;
}
static void snd_bed(float *l, float *r, int n) {
    float roar = 0.022f * (0.45f + 0.55f * S_gust), whis = 0.010f * S_gust * S_gust;
    float wf = 520 + 260 * sinf(S_t * 0.21f) + 160 * sinf(S_t * 0.53f + 1);
    float wg = tanf(3.14159f * wf / MGS_SR), wk = 1 / 9.0f;
    float lc = 1 - expf(-6.2832f * 240 / MGS_SR);
    /* slide: level from belly contact x speed; pitch up with speed; ice brighter, slush darker */
    float sp = S_speed > 0 ? S_speed : 0;
    float want = smoothstepf(0.3f, 0.7f, S_slide) * sqrtf(smoothstepf(0.8f, 10.0f, sp)) * 0.11f;
    float fc = (300 + 130 * sp) * (1 + 0.5f * S_ice) * (1 - 0.45f * S_pool) * (1 + 0.3f * sinf(S_t * 0.8f) * sinf(S_t * 0.31f + 2));
    g_fc += (fc - g_fc) * 0.2f;
    float sg = tanf(3.14159f * g_fc / MGS_SR), sk = 1 / 1.6f;
    float grit = (1 - S_ice) * (1 - S_pool) * (0.06f + 0.025f * sp), thr = 1 - (0.004f + 0.002f * sp);
    float flut = 0.85f + 0.15f * sinf(S_t * (3 + sp * 0.9f)) * sinf(S_t * 1.7f);
    /* sea: low swell rolling in every ~7 s */
    float sw = 0.5f + 0.5f * sinf(S_t * 0.9f), seaa = 0.03f * S_sea * (0.25f + sw * sw);
    float sc = 1 - expf(-6.2832f * (180 + 220 * sw) / MGS_SR);
    for (int i = 0; i < n; i++) {
        g_lev += (want * flut - g_lev) * 0.002f;
        for (int c = 0; c < 2; c++) {
            WR ^= WR << 13; WR ^= WR >> 17; WR ^= WR << 5;
            float x = (float)(int32_t)WR * (1.0f / 2147483648.0f), bp, y;
            float *w = W[c];
            w[0] += (x - w[0]) * lc; w[1] += (w[0] - w[1]) * lc;
            svf(WS[c], x, wg, wk, &bp);
            y = w[1] * 4 * roar + bp * whis;
            svf(BS[c], x, sg, sk, &bp);
            float imp = (x > thr || x < -thr) ? x * 3 : 0;                 /* snow grit: sparse clicks, high-passed */
            float ck = imp - CK[c]; CK[c] += (imp - CK[c]) * 0.35f;
            y += g_lev * (bp + ck * grit);
            SEA_[c][0] += (x - SEA_[c][0]) * sc; SEA_[c][1] += (SEA_[c][0] - SEA_[c][1]) * sc;
            y += SEA_[c][1] * seaa * 4;
            if (c) r[i] += y; else l[i] += y;
        }
    }
}

static const mgs_audio_cb SND_CB = { snd_tick, snd_event, snd_bed };

/* ---------------- game thread ---------------- */
static struct { int on, steps, nf, state, fst[NLOST]; float called[NLOST], chat[NLOST], pcall, slide; uint32_t r; } SG;
static float sg_rand(void) { SG.r = SG.r * 1664525u + 1013904223u; return (SG.r >> 8) * (1.0f / 16777216.0f); }
static void snd_sync(void) {
    SG.steps = (int)floorf(G.waddle / MGS_PI); SG.nf = G.nf; SG.state = G.state; SG.slide = G.slide; SG.pcall = G.player_call;
    for (int k = 0; k < NLOST; k++) { SG.fst[k] = (int)floorf(G.lost[k].phase / MGS_PI); SG.called[k] = G.lost[k].called; SG.chat[k] = 4 + 8 * sg_rand(); }
}
static void snd_start(int live) {
    SG.on = mgs_audio_init(live, &SND_CB, 0x9E11u ^ G.seed);
    SG.r = 0x51DEu ^ G.seed;
    snd_sync();
}
static void snd_frame(void) {
    if (!SG.on) return;
    float px = G.pos.x, py = G.pos.y, pz = G.pos.z;
    float ice = bil(BLUE, px, pz), pool = bil(POOL, px, pz);
    mgs_audio_set_ctl(C_PX, px); mgs_audio_set_ctl(C_PY, py); mgs_audio_set_ctl(C_PZ, pz);
    mgs_audio_set_ctl(C_SPEED, G.speed); mgs_audio_set_ctl(C_SLIDE, G.state == S_PLAY ? G.slide : 0);
    mgs_audio_set_ctl(C_ICE, ice); mgs_audio_set_ctl(C_POOL, pool);
    mgs_audio_set_ctl(C_SEA, 1 - smoothstepf(0.4f, 5.0f, gh(px, pz)));
    mgs_audio_set_ctl(C_RX, G.rookery.x); mgs_audio_set_ctl(C_RZ, G.rookery.z);
    mgs_audio_set_ctl(C_RY, surface(G.rookery.x, G.rookery.z)); mgs_audio_set_ctl(C_RR, G.rook_r);
    mgs_audio_set_ctl(C_HOME, G.state == S_FINALE);
    vec3 f = v3_norm(v3(G.look.x - G.cam.x, G.look.y - G.cam.y, G.look.z - G.cam.z));
    mgs_audio_listener(G.cam.x, G.cam.y, G.cam.z, f.x, f.y, f.z);
    if (G.state != SG.state) {
        if (G.state == S_FINALE) mgs_audio_post(E_HOME, 0, 0, G.rookery.x, mgs_audio_ctl(C_RY), G.rookery.z);
        else { snd_sync(); return; }                       /* a new summer: everything re-placed */
        SG.state = G.state;
    }
    /* feet: one plant per half waddle cycle, alternating sides */
    int st = (int)floorf(G.waddle / MGS_PI);
    if (st != SG.steps) {
        if (G.speed > 0.35f && G.slide < 0.5f && G.state == S_PLAY) {
            float s = (st & 1) ? 0.16f : -0.16f;
            mgs_audio_post(E_FOOT, fminf(G.speed / 4.6f, 1.2f), 0, px + cosf(G.yaw) * s, py, pz - sinf(G.yaw) * s);
        }
        SG.steps = st;
    }
    if (G.slide >= 0.5f && SG.slide < 0.5f && G.speed > 1.5f) mgs_audio_post(E_FLOP, fminf(G.speed / 6, 1), 0, px, py, pz);
    if (G.slide < 0.5f && SG.slide >= 0.5f && G.state == S_PLAY) mgs_audio_post(E_UP, 0, 0, px, py, pz);
    SG.slide = G.slide;
    if (G.player_call > SG.pcall + 0.01f) mgs_audio_post(E_PCALL, 0, 0, px, py + 1.1f, pz);
    SG.pcall = G.player_call;
    for (int k = 0; k < NLOST; k++) {
        penguin *q = &G.lost[k];
        int fs = (int)floorf(q->phase / MGS_PI);
        if (q->following && fs != SG.fst[k])
            mgs_audio_post(E_FFOOT, bil(BLUE, q->p.x, q->p.z), bil(POOL, q->p.x, q->p.z), q->p.x, q->p.y, q->p.z);
        SG.fst[k] = fs;
        if (!q->following && q->called > SG.called[k] + 0.01f)
            mgs_audio_post(E_CALL, (float)k, G.player_call > 0.8f, q->p.x, q->p.y + 1.1f, q->p.z);
        SG.called[k] = q->called;
        if (q->following && (SG.chat[k] -= 1.0f / 60) <= 0) {
            SG.chat[k] = 7 + 12 * sg_rand();
            mgs_audio_post(E_CALL, (float)k, 2, q->p.x, q->p.y + 1.1f, q->p.z);
        }
    }
    if (G.nf > SG.nf) {
        for (int k = 0; k < NLOST; k++)
            if (G.lost[k].following && G.lost[k].slot == G.nf - 1)
                mgs_audio_post(E_FOUND, (float)k, 0, G.lost[k].p.x, G.lost[k].p.y + 1.1f, G.lost[k].p.z);
    }
    SG.nf = G.nf;
}
