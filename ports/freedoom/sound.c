/* Sound for doomgeneric: mixes the noises of the game and the music, and hands both to /dev/audio. */
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "i_sound.h"
#include "m_misc.h"
#include "memio.h"
#include "mus2mid.h"
#include "port.h"
#include "w_wad.h"
#include "z_zone.h"

#define RATE 48000
#define CHUNK 480                                   /* 10 ms */
#define AHEAD (RATE / 1000 * 45)                    /* so much is on its way to the ear */
int use_libsamplerate;                              /* settings that i_sound.c keeps in the file */
float libsamplerate_scale = 1;

struct noise { int lump; uint32_t n, rate; const uint8_t *s; struct noise *next; };
static struct noise *noises;
static struct channel { const struct noise *n; double at; float l, r, nl, nr; } channel[16];
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_t thread;
static int fd = -1;
static volatile bool running;
static bool prefix, paused;
static float loud = .5f;

static uint64_t now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000 + (uint64_t)t.tv_nsec / 1000000; }
static void add_channel(struct channel *c, float (*out)[2]) {
    const struct noise *s = c->n;
    double step = (double)s->rate / RATE;
    for (int i = 0; i < CHUNK; i++, c->at += step) {
        uint32_t k = (uint32_t)c->at;
        if (k + 1 >= s->n) { c->n = NULL; return; }
        float t = (float)(c->at - k), v = ((float)s->s[k] * (1 - t) + (float)s->s[k + 1] * t - 128) / 128;
        c->l += (c->nl - c->l) * .01f; c->r += (c->nr - c->r) * .01f; /* no crackle when the volume changes */
        out[i][0] += v * c->l; out[i][1] += v * c->r;
    }
}
static int16_t squeeze(float v) {                   /* loud places are bent, not cut */
    float a = v < 0 ? -v : v;
    if (a > .7f) a = .7f + .3f * (a - .7f) / (a - .7f + .3f);
    return (int16_t)(v < 0 ? -a * 32000 : a * 32000);
}
static void *mixer(void *x) {
    static float mix[CHUNK][2], tune[CHUNK][2];
    static int16_t out[CHUNK][2];
    static float slow[2];                           /* the part that does not move: half waves have one, and no loudspeaker plays it */
    uint64_t t0 = now_ms(), sent = 0;
    while (running) {
        uint64_t due = (now_ms() - t0) * (RATE / 1000);
        if (sent > due + AHEAD) { usleep(4000); continue; }
        if (sent < due) sent = due;                 /* the computer was busy: what is late is left out */
        memset(mix, 0, sizeof mix); memset(tune, 0, sizeof tune);
        pthread_mutex_lock(&lock);
        for (int i = 0; i < 16; i++) if (channel[i].n) add_channel(&channel[i], mix);
        if (!paused) music_render(tune, CHUNK);
        float l = loud;
        pthread_mutex_unlock(&lock);
        for (int i = 0; i < CHUNK; i++) for (int k = 0; k < 2; k++) { float v = mix[i][k] * .55f + tune[i][k] * 1.9f * l; slow[k] += (v - slow[k]) * .002f; out[i][k] = squeeze(v - slow[k]); }
        if (write(fd, out, sizeof out) < 0) running = false;
        sent += CHUNK;
    }
    return x;
}
static bool device(void) {                          /* for noises and music alike */
    static const int16_t nothing[CHUNK][2];
    if (running) return true;
    if (fd < 0 && (fd = open("/dev/audio", O_WRONLY)) < 0) return false;
    if (write(fd, nothing, sizeof nothing) < 0) { close(fd); fd = -1; return false; } /* there is no sound card */
    running = true;
    if (pthread_create(&thread, NULL, mixer, NULL)) running = false;
    return running;
}
static void shut(void) { if (!running) return; running = false; pthread_join(thread, NULL); close(fd); fd = -1; }

/* ---- noises ---- */
static boolean sfx_init(boolean use_prefix) { prefix = use_prefix; settings_load(); return device(); } /* the first of ours that is called after the settings have their places, and before they are used */
static int sfx_lump(sfxinfo_t *s) {
    char name[9];
    if (s->link) s = s->link;
    M_snprintf(name, sizeof name, "%s%s", prefix ? "ds" : "", s->name);
    return W_GetNumForName(name);
}
static const struct noise *noise(int lump) {        /* 3, rate, length, 16 samples of nothing, the noise, and 16 of nothing again */
    for (struct noise *n = noises; n; n = n->next) if (n->lump == lump) return n->n ? n : NULL;
    struct noise *n = calloc(1, sizeof *n);
    size_t size = (size_t)W_LumpLength((unsigned)lump);
    if (!n) return NULL;
    const uint8_t *d = W_CacheLumpNum(lump, PU_STATIC);
    n->lump = lump;
    if (size > 8 + 48 && d[0] == 3 && d[1] == 0) {
        uint32_t len = d[4] | d[5] << 8 | d[6] << 16 | (uint32_t)d[7] << 24, rate = d[2] | (uint32_t)d[3] << 8;
        uint8_t *s = len > 48 && len <= size - 8 && rate ? malloc(len - 32) : NULL;
        if (s) { memcpy(s, d + 24, len - 32); n->s = s; n->n = len - 32; n->rate = rate; }
    }
    W_ReleaseLumpNum(lump);
    n->next = noises;
    noises = n;
    return n->n ? n : NULL;
}
static void sfx_place(int c, int vol, int sep) {    /* sep: 0 left, 254 right */
    if (c < 0 || c >= 16) return;
    channel[c].nl = (float)((254 - sep) * vol) / (127.f * 254); channel[c].nr = (float)(sep * vol) / (127.f * 254);
}
static void sfx_params(int c, int vol, int sep) { pthread_mutex_lock(&lock); sfx_place(c, vol, sep); pthread_mutex_unlock(&lock); }
static int sfx_start(sfxinfo_t *s, int c, int vol, int sep) {
    if (c < 0 || c >= 16) return -1;
    const struct noise *n = noise(s->lumpnum);
    pthread_mutex_lock(&lock);
    channel[c].n = n; channel[c].at = 0;
    sfx_place(c, vol, sep);
    channel[c].l = channel[c].nl; channel[c].r = channel[c].nr;
    pthread_mutex_unlock(&lock);
    return n ? c : -1;
}
static void sfx_stop(int c) { if (c < 0 || c >= 16) return; pthread_mutex_lock(&lock); channel[c].n = NULL; pthread_mutex_unlock(&lock); }
static boolean sfx_playing(int c) { return running && c >= 0 && c < 16 && channel[c].n; }
static void sfx_update(void) {}
static void sfx_cache(sfxinfo_t *s, int n) {}
static snddevice_t devices[] = {SNDDEVICE_SB, SNDDEVICE_PAS, SNDDEVICE_GUS, SNDDEVICE_WAVEBLASTER, SNDDEVICE_SOUNDCANVAS, SNDDEVICE_AWE32, SNDDEVICE_ADLIB, SNDDEVICE_GENMIDI};
sound_module_t DG_sound_module = {devices, arrlen(devices), sfx_init, shut, sfx_lump, sfx_update, sfx_params, sfx_start, sfx_stop, sfx_playing, sfx_cache};

/* ---- music ---- */
struct song { uint8_t *d; size_t n; };
static boolean mus_init(void) {
    int l = W_CheckNumForName("GENMIDI");
    bool ok = l >= 0 && music_open(W_CacheLumpNum(l, PU_STATIC), (size_t)W_LumpLength((unsigned)l));
    return ok && device();
}
static void mus_volume(int v) { float x = (float)v / 127; pthread_mutex_lock(&lock); loud = x; pthread_mutex_unlock(&lock); }
static void mus_pause(void) { pthread_mutex_lock(&lock); paused = true; pthread_mutex_unlock(&lock); }
static void mus_resume(void) { pthread_mutex_lock(&lock); paused = false; pthread_mutex_unlock(&lock); }
static void *mus_register(void *data, int len) {    /* the game keeps its own form of MIDI, Freedoom has ordinary files */
    struct song *s = calloc(1, sizeof *s);
    if (!s || len < 4) { free(s); return NULL; }
    if (!memcmp(data, "MUS\x1a", 4)) {
        MEMFILE *in = mem_fopen_read(data, (size_t)len), *out = mem_fopen_write();
        void *p; size_t n;
        if (!mus2mid(in, out)) { mem_get_buf(out, &p, &n); if ((s->d = malloc(n))) { memcpy(s->d, p, n); s->n = n; } }
        mem_fclose(in); mem_fclose(out);
    } else if ((s->d = malloc((size_t)len))) { memcpy(s->d, data, (size_t)len); s->n = (size_t)len; }
    return s;
}
static void mus_stop(void) { pthread_mutex_lock(&lock); music_stop(); pthread_mutex_unlock(&lock); }
static void mus_unregister(void *h) { struct song *s = h; if (!s) return; mus_stop(); free(s->d); free(s); }
static void mus_play(void *h, boolean again) { struct song *s = h; pthread_mutex_lock(&lock); if (s && s->d) music_play(s->d, s->n, again); paused = false; pthread_mutex_unlock(&lock); }
static boolean mus_playing(void) { return music_playing(); }
music_module_t DG_music_module = {devices, arrlen(devices), mus_init, shut, mus_volume, mus_pause, mus_resume, mus_register, mus_unregister, mus_play, mus_stop, mus_playing, NULL};
