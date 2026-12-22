/* Sound: short system sounds, computed when they are needed, and WAV files. The device takes 48 kHz, 16 bit, stereo. */
#include <nova.h>

#define RATE 48000
static void strike(float *b, int n, double at, double hz, double secs, double level) { /* a soft bell: three partials that fade at different speeds */
    static const double part[3][3] = {{1, 1, 1}, {2.01, .28, .55}, {3.02, .10, .3}};
    for (int k = 0; k < 3; k++) {
        double w = 2 * PI * hz * part[k][0] / RATE, a = level * part[k][1], fall = exp(-5 / (secs * part[k][2] * RATE)), x = 0;
        for (int i = (int)(at * RATE), j = 0; i < n; i++, j++, x += w) { b[i] += (float)(a * sin(x) * (j < 96 ? j / 96.0 : 1)); a *= fall; if (x > 2 * PI) x -= 2 * PI; }
    }
}
static i16 *make(int id, int n) {
    float *b = calloc((size_t)n, sizeof *b);
    i16 *o = malloc((size_t)n * 4);
    if (b && o) {
        if (id == SND_POP) strike(b, n, 0, 740, .07, .5);
        else if (id == SND_NOTE) { strike(b, n, 0, 1046.5, .26, .24); strike(b, n, .085, 1568, .24, .2); }
        else if (id == SND_TRASH) { /* crumpled paper: grains of noise */
            u32 r = 0x2545F491;
            float env = 0, low = 0;
            for (int i = 0; i < n; i++) {
                r ^= r << 13; r ^= r >> 17; r ^= r << 5;
                if (r % 900 == 0) env = .25f + (float)(r >> 20 & 255) / 400;
                env *= .9975f;
                low += ((float)(r & 0xFFFF) / 32768 - 1 - low) * .45f;
                b[i] = low * env * (1 - (float)i / (float)n) * .8f;
            }
        } else { static const double chord[] = {523.25, 659.25, 783.99, 1046.5}; for (int i = 0; i < 4; i++) strike(b, n, i * .045, chord[i], .26, .22); }
        for (int i = 0; i < n; i++) {
            float s = b[i] * (i > n - 480 ? (float)(n - i) / 480 : 1) * 26000; /* never ends with a click */
            o[i * 2] = o[i * 2 + 1] = (i16)CLAMP(s, -32000.f, 32000.f);
        }
    }
    free(b);
    return o;
}
void sound_play(int id) {
    static i16 *made[SND_TEST + 1];
    char v[8];
    int n = id == SND_POP ? RATE / 12 : RATE / 3, fd; /* fits into the buffer of the device, so writing never waits */
    if (id != SND_TEST && config_get("sounds", v, sizeof v) && *v == '0') return;
    if (!made[id] && !(made[id] = make(id, n))) return;
    if ((fd = open("/dev/audio", O_WRONLY | O_NONBLOCK)) < 0) return;
    write(fd, made[id], (size_t)n * 4);
    close(fd); /* what was written is still played */
}

/* WAV files: PCM with 8, 16 or 24 bit, any sample rate and number of channels. */
static u32 le(const u8 *p, int k) { u32 v = 0; while (k--) v = v << 8 | p[k]; return v; }
int wav_open(struct wav *w, const char *path) {
    size_t n;
    u32 len = 0;
    *w = (struct wav){.file = read_file(path, &n)};
    if (!w->file) return -ENOENT;
    const u8 *f = w->file;
    if (n > 44 && !memcmp(f, "RIFF", 4) && !memcmp(f + 8, "WAVE", 4)) for (size_t i = 12; i + 8 <= n && !w->data;) {
        size_t l = le(f + i + 4, 4);
        if (!memcmp(f + i, "fmt ", 4) && i + 24 <= n) { u32 kind = le(f + i + 8, 2); w->channels = le(f + i + 10, 2); w->rate = le(f + i + 12, 4); w->bits = kind == 1 || kind == 0xFFFE ? le(f + i + 22, 2) : 0; }
        if (!memcmp(f + i, "data", 4)) { w->data = f + i + 8; len = (u32)MIN(l, n - i - 8); }
        i += 8 + l + (l & 1);
    }
    if (!w->data || w->rate < 1000 || w->rate > 400000 || !w->channels || w->channels > 8 || (w->bits != 8 && w->bits != 16 && w->bits != 24)) { wav_close(w); return -EINVAL; }
    w->frames = len / (w->channels * w->bits / 8);
    return 0;
}
void wav_close(struct wav *w) { free(w->file); *w = (struct wav){0}; }
int wav_sample(const struct wav *w, u32 i, int ch) {
    u32 b = w->bits / 8;
    if (i >= w->frames) return 0;
    const u8 *p = w->data + ((size_t)i * w->channels + MIN((u32)ch, w->channels - 1)) * b;
    return b == 1 ? (*p - 128) * 256 : (i16)le(p + b - 2, 2);
}
int wav_read(const struct wav *w, double *at, i16 (*out)[2], int n, int percent) {
    double step = (double)w->rate / RATE;
    int k = 0;
    for (; k < n && *at < w->frames; k++, *at += step) for (int c = 0; c < 2; c++) {
        u32 i = (u32)*at;
        double t = *at - i;
        out[k][c] = (i16)((wav_sample(w, i, c) * (1 - t) + wav_sample(w, i + 1, c) * t) * percent / 100);
    }
    return k;
}
int sound_wav(const char *path) {
    static i16 o[4096][2];
    struct wav w;
    double at = 0;
    int e = wav_open(&w, path), n;
    if (e) return e;
    int fd = open("/dev/audio", O_WRONLY);
    if (fd < 0) e = fd;
    while (!e && (n = wav_read(&w, &at, o, 4096, 100))) { ssize_t r = write(fd, o, (size_t)n * 4); if (r < 0) e = (int)r; }
    if (fd >= 0) close(fd);
    wav_close(&w);
    return e;
}
