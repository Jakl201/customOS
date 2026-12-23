/* Plays MIDI files on voices that work like those of the FM chips of 1993 (Yamaha YM3812): each has two sine generators with envelopes, and the first one
 * bends the phase of the second. What an instrument sounds like comes from the GENMIDI lump of the game, which holds the register values for these chips.
 * The curves of the envelopes follow the times in the data sheet of the chip. */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "port.h"

#define RATE 48000
#define BLOCK 16                                    /* the envelopes are calculated once for so many frames */
#define VOICES 40
#define SILENT 96.f                                 /* decibels below the loudest */
#define RECORD 36                                   /* bytes of an instrument */

enum { ATTACK, DECAY, SUSTAIN, RELEASE };
struct op { uint32_t phase, inc; int state, wave; float env, gain, step, level, hold, rate[4]; bool keeps, tremolo; };
struct voice { struct op m, c; bool on, used, both; int ch, key, note, vel; float feedback, last[2], tune, off; uint32_t age; const uint8_t *reg; };
struct track { const uint8_t *p, *end; uint32_t next; uint8_t status; bool done; };
static struct channel { int program, vol, expr, pan; float bend; } chan[16];
static struct voice voice[VOICES];
static struct track track[64];
static const uint8_t *bank, *song;
static size_t song_size;
static int ntracks, division;
static uint32_t ticks, ages, trem;
static double due, per_tick;                        /* frames until the next tick, frames per tick */
static bool playing, repeat;
static float wave[4][1024];

static uint32_t be(const uint8_t *p, int n) { uint32_t v = 0; while (n--) v = v << 8 | *p++; return v; }
static float decibel(float d) { return d >= SILENT ? 0 : exp2f(d * -.1660964f); }

/* ---- voices ---- */
static void op_set(struct op *o, const uint8_t *r, int octave, int code, float freq) { /* r: the registers 20, 60, 80, E0, 40 (upper two bits), 40 (level) */
    static const uint8_t mult[16] = {1, 2, 4, 6, 8, 10, 12, 14, 16, 18, 20, 20, 24, 24, 30, 30}; /* halves */
    static const float slope[4] = {0, 3, 1.5f, 6}; /* decibels per octave */
    int shift = r[0] & 16 ? code : code >> 2;
    const int four[4] = {r[1] >> 4, r[1] & 15, 0, r[2] & 15};
    o->inc = (uint32_t)(freq * (float)mult[r[0] & 15] / 2 * (4294967296.f / RATE));
    o->wave = r[3] & 3;
    o->level = (float)(r[5] & 63) * .75f + fmaxf(0, slope[r[4] >> 6] * ((float)octave - 1.5f));
    o->hold = (r[2] >> 4) == 15 ? 93 : (float)(r[2] >> 4) * 3;
    o->keeps = r[0] & 32; o->tremolo = r[0] & 128;
    for (int i = 0; i < 4; i++) { /* attack: how fast the distance shrinks; the others: decibels, both per block */
        int k = four[i] ? four[i] * 4 + shift : 0;
        float t = k ? (i == ATTACK ? 2826.24f : 39280.64f) * exp2f((float)(4 - (k > 63 ? 63 : k)) / 4) : 0, ms = BLOCK * 1000.f / RATE;
        o->rate[i] = !k ? 0 : i == ATTACK ? (k >= 60 ? 1 : 1 - expf(-6.2f * ms / t)) : SILENT * ms / t;
    }
}
static void op_block(struct op *o, float extra, float shake) {
    switch (o->state) {
    case ATTACK: o->env -= o->env * o->rate[ATTACK]; if (o->env < .2f) { o->env = 0; o->state = DECAY; } break;
    case DECAY: o->env += o->rate[DECAY]; if (o->env >= o->hold) { o->env = o->hold; o->state = SUSTAIN; } break;
    case SUSTAIN: if (!o->keeps) o->env += o->rate[RELEASE]; break;
    case RELEASE: o->env += o->rate[RELEASE]; break;
    }
    if (o->env > SILENT) o->env = SILENT;
    o->step = (decibel(o->env + o->level + extra + (o->tremolo ? shake : 0)) - o->gain) / BLOCK;
}
static void pitch(struct voice *v) {
    float f = 440 * exp2f(((float)(v->note - 57) + v->tune + chan[v->ch].bend) / 12), block = f; /* these chips play an octave higher than the note says; the instruments expect it */
    int octave = 0;
    while (octave < 7 && block * 1048576 / 49716 >= 1024) { block /= 2; octave++; }
    int code = octave * 2 + (block * 1048576 / 49716 >= 512);
    op_set(&v->m, v->reg, octave, code, f); op_set(&v->c, v->reg + 7, octave, code, f);
}
static void loudness(struct voice *v) {
    float x = (float)(v->vel * chan[v->ch].vol) / (127.f * 127) * (float)chan[v->ch].expr / 127;
    v->off = x > 0 ? fminf(SILENT, -10 * log2f(x)) : SILENT; /* half of it sounds 10 decibels softer */
}
static struct voice *take(void) {                   /* a free one, else the most silent of those released, else the oldest */
    struct voice *b = NULL;
    for (int i = 0; i < VOICES; i++) if (!voice[i].used) return &voice[i];
    for (int i = 0; i < VOICES; i++) if (!voice[i].on && (!b || voice[i].c.env > b->c.env)) b = &voice[i];
    for (int i = 0; i < VOICES && !b; i++) if (ages - voice[i].age >= VOICES - 1) b = &voice[i];
    return b ? b : &voice[0];
}
static void key_off(struct voice *v) { v->on = false; v->m.state = v->c.state = RELEASE; }
static void note_off(int ch, int key) { for (int i = 0; i < VOICES; i++) if (voice[i].on && voice[i].ch == ch && voice[i].key == key) key_off(&voice[i]); }
static void note_on(int ch, int key, int vel) {
    int n = ch == 9 ? 128 + key - 35 : chan[ch].program;
    if (!vel) { note_off(ch, key); return; }
    if (ch == 9 && (key < 35 || key > 81)) return;
    const uint8_t *r = bank + 8 + n * RECORD;
    int flags = r[0] | r[1] << 8;
    note_off(ch, key);
    for (int second = 0; second < (flags & 4 ? 2 : 1); second++) {
        struct voice *v = take();
        const uint8_t *reg = r + 4 + second * 16;
        memset(v, 0, sizeof *v);
        v->used = v->on = true;
        v->ch = ch; v->key = key; v->vel = vel; v->reg = reg; v->age = ages++;
        v->note = (flags & 1 ? r[3] : ch == 9 ? 60 : key) + (int16_t)(reg[14] | reg[15] << 8);
        while (v->note < 0) v->note += 12;
        while (v->note > 95) v->note -= 12;
        v->tune = second ? (float)(r[2] / 2 - 64) / 32 : 0;
        v->both = reg[6] & 1;
        v->feedback = reg[6] >> 1 & 7 ? exp2f((float)(reg[6] >> 1 & 7) - 9) * 4 : 0;
        v->m.env = v->c.env = SILENT;
        pitch(v);
        loudness(v);
    }
}
static void quiet(bool at_once) { for (int i = 0; i < VOICES; i++) if (voice[i].used) { key_off(&voice[i]); if (at_once) voice[i].used = false; } }
static void voice_block(struct voice *v, float (*out)[2], int n, float shake) {
    float pan = (float)chan[v->ch].pan / 127, l = .16f * sqrtf(1 - .75f * pan), r = .16f * sqrtf(.25f + .75f * pan);
    struct op *m = &v->m, *c = &v->c;
    op_block(m, v->both ? v->off : 0, shake); op_block(c, v->off, shake);
    if (v->c.env >= SILENT && (!v->both || v->m.env >= SILENT)) { v->used = false; return; }
    const float *wm = wave[m->wave], *wc = wave[c->wave];
    for (int i = 0; i < n; i++) {
        m->gain += m->step; c->gain += c->step;
        float a = wm[(m->phase + (uint32_t)(int64_t)((v->last[0] + v->last[1]) * v->feedback * 4294967296.f)) >> 22] * m->gain, s; /* turns of the circle, 1 = once around */
        v->last[1] = v->last[0]; v->last[0] = a;
        if (v->both) s = a + wc[c->phase >> 22] * c->gain; else s = wc[(c->phase + (uint32_t)(int64_t)(a * 4 * 4294967296.f)) >> 22] * c->gain;
        m->phase += m->inc; c->phase += c->inc;
        out[i][0] += s * l; out[i][1] += s * r;
    }
}

/* ---- the file ---- */
static uint32_t number(struct track *t) { uint32_t v = 0; for (int i = 0; i < 4 && t->p < t->end; i++) { uint8_t b = *t->p++; v = v << 7 | (b & 127); if (!(b & 128)) break; } return v; }
static void event(struct track *t) {
    if (t->p >= t->end) { t->done = true; return; }
    if (*t->p & 128) t->status = *t->p++;
    int s = t->status, ch = s & 15, need = s >= 0xF0 ? 0 : (s >> 4) == 12 || (s >> 4) == 13 ? 1 : 2;
    if (!(s & 128) || t->end - t->p < need) { t->done = true; return; }
    int a = need ? t->p[0] & 127 : 0, b = need > 1 ? t->p[1] & 127 : 0;
    t->p += need;
    switch (s >> 4) {
    case 8: note_off(ch, a); break;
    case 9: note_on(ch, a, b); break;
    case 11:
        if (a == 7) chan[ch].vol = b; else if (a == 11) chan[ch].expr = b; else if (a == 10) chan[ch].pan = b;
        else if (a == 120 || a == 123) { for (int i = 0; i < VOICES; i++) if (voice[i].on && voice[i].ch == ch) key_off(&voice[i]); }
        else if (a == 121) { chan[ch].expr = 127; chan[ch].bend = 0; }
        if (a == 7 || a == 11) for (int i = 0; i < VOICES; i++) if (voice[i].used && voice[i].ch == ch) loudness(&voice[i]);
        break;
    case 12: chan[ch].program = a; break;
    case 14:
        chan[ch].bend = (float)((b << 7 | a) - 8192) / 4096;
        for (int i = 0; i < VOICES; i++) if (voice[i].used && voice[i].ch == ch) pitch(&voice[i]);
        break;
    case 15: {
        int kind = s == 0xFF && t->p < t->end ? *t->p++ : -1;
        uint32_t n = number(t);
        if (n > (uint32_t)(t->end - t->p) || kind == 0x2F) { t->done = true; return; }
        if (kind == 0x51 && n == 3 && be(t->p, 3)) per_tick = be(t->p, 3) / 1e6 / division * RATE;
        t->p += n;
        t->status = 0;
    }
    }
}
static bool rewind_song(void) {
    size_t at = 14;
    if (song_size < 22 || memcmp(song, "MThd", 4) || be(song + 4, 4) < 6) return false;
    division = (int)be(song + 12, 2);
    if (!division || division & 0x8000) return false;
    at = 8 + (size_t)be(song + 4, 4);
    for (ntracks = 0; at + 8 <= song_size && ntracks < 64;) {
        size_t n = be(song + at + 4, 4);
        bool mine = !memcmp(song + at, "MTrk", 4);
        at += 8;
        if (n > song_size - at) n = song_size - at;
        if (mine) { struct track *t = &track[ntracks++]; *t = (struct track){.p = song + at, .end = song + at + n}; t->next = number(t); }
        at += n;
    }
    for (int i = 0; i < 16; i++) chan[i] = (struct channel){.vol = 100, .expr = 127, .pan = 64};
    per_tick = .5 / division * RATE;
    ticks = 0;
    due = 0;
    return ntracks > 0;
}
static void tick(void) {                            /* everything that happens at this moment */
    bool any = false;
    for (int i = 0; i < ntracks; i++) {
        struct track *t = &track[i];
        while (!t->done && t->next <= ticks) { event(t); if (!t->done) t->next += number(t); }
        any |= !t->done;
    }
    ticks++;
    if (any) return;
    if (ticks < 2 || !repeat || !rewind_song()) playing = false; /* one without length would repeat for ever at once */
    quiet(false);
}

bool music_open(const uint8_t *genmidi, size_t n) {
    if (n < 8 + 175 * RECORD || memcmp(genmidi, "#OPL_II#", 8)) return false;
    bank = genmidi;
    for (int i = 0; i < 1024; i++) {
        float s = sinf(((float)i + .5f) * 6.2831853f / 1024);
        wave[0][i] = s; wave[1][i] = s > 0 ? s : 0; wave[2][i] = fabsf(s); wave[3][i] = i & 256 ? 0 : fabsf(s);
    }
    return true;
}
bool music_play(const uint8_t *midi, size_t n, bool again) {
    music_stop();
    song = midi; song_size = n; repeat = again;
    return playing = bank && rewind_song();
}
void music_stop(void) { playing = false; quiet(true); }
bool music_playing(void) { return playing; }
void music_render(float (*out)[2], int frames) {
    if (!bank) return;
    for (int at = 0; at < frames; at += BLOCK) {
        int n = frames - at < BLOCK ? frames - at : BLOCK;
        for (due -= n; playing && due < 0; due += per_tick) tick();
        trem += (uint32_t)n;
        float x = (float)(trem % 12973) / 12973, shake = (x < .5f ? x : 1 - x) * 2; /* 3.7 times a second, one decibel */
        for (int i = 0; i < VOICES; i++) if (voice[i].used) voice_block(&voice[i], out + at, n, shake);
    }
}
