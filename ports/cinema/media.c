/* The player behind the window: one thread reads the file, one makes pictures and one makes sound out of it. The sound sets the pace: how much of it has been heard is known exactly. */
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/soundcard.h>
#include <errno.h>
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/cpu.h>
#include <libavutil/display.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libavutil/pixdesc.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
#include "media.h"

#define RATE 48000
#define AHEAD (RATE / 6)                /* so much sound is handed over in advance: enough for a busy computer, and a pause is heard at once */
#define PICTURES 4
#define TEXTS 4096

struct queue { AVPacket **p; int first, n, cap; size_t bytes; };
struct shot { AVFrame *f; double at; };
struct line { double from, to; char *s; };

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed = PTHREAD_COND_INITIALIZER;
static struct media_info info;
static bool open_, quit, playing, ended;
static pthread_t reader, painter, singer;
static bool has_painter, has_singer;

static AVFormatContext *fmt;
static AVCodecContext *vc, *ac, *tc;
static int vs = -1, as = -1, ts = -1, sounds[8], texts[8];
static double begin;                    /* the time stamps of the file begin here */
static struct queue vq, aq;
static bool read_all;                   /* the end of the file was reached */
static uint32_t serial;                /* one more after every jump: what was read before counts no longer */
static double wanted;                   /* where the last jump went; what comes before is not shown */
static bool jump;

static struct shot shots[PICTURES];     /* finished pictures that wait for their time */
static int nshots;
static AVFrame *now_shown;
static uint32_t shown_serial;
static bool fresh, video_done, audio_done;
static int count, dropped;
static double apart;

static bool sound_dead;                 /* no device, or it is refused */
static int device = -1;
static bool sung;                       /* since the last jump there was sound, so the clock follows it */
static double sung_to;                  /* the time in the file of the last sample that was handed over */
static double base_t; static int64_t base_at; /* the clock without sound: this time in the file was at this time of the computer */
static double loud = .8;
static char trouble[200];
static struct line lines[TEXTS];
static int nlines;

static int64_t ticks(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000000ll + t.tv_nsec; }
static void wait_ms(int ms) { /* with the lock: until something changes, but not longer */
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    t.tv_nsec += ms * 1000000l;
    t.tv_sec += t.tv_nsec / 1000000000; t.tv_nsec %= 1000000000;
    pthread_cond_timedwait(&changed, &lock, &t);
}

/* ---- the clock, all with the lock ---- */
static double unheard(void) { if (device < 0) return 0; int n = 0; return !ioctl(device, SNDCTL_DSP_GETODELAY, &n) && n > 0 ? (double)n / (4 * RATE) : 0; }
static bool by_sound(void) { return info.sound && !sound_dead && !audio_done; }
static double clock_now(void) {
    if (by_sound()) return sung ? sung_to - unheard() : wanted;
    return playing ? base_t + (double)(ticks() - base_at) / 1e9 : base_t;
}
static void clock_set(double t) { base_t = t; base_at = ticks(); }

/* ---- packets ---- */
static bool put(struct queue *q, AVPacket *p) {
    if (q->n == q->cap) {
        int cap = q->cap * 2 + 64;
        AVPacket **m = malloc((size_t)cap * sizeof *m);
        if (!m) return false;
        for (int i = 0; i < q->n; i++) m[i] = q->p[(q->first + i) % q->cap];
        free(q->p);
        q->p = m; q->cap = cap; q->first = 0;
    }
    q->p[(q->first + q->n++) % q->cap] = p;
    q->bytes += (size_t)p->size;
    return true;
}
static AVPacket *take(struct queue *q) { if (!q->n) return NULL; AVPacket *p = q->p[q->first]; q->first = (q->first + 1) % q->cap; q->n--; q->bytes -= (size_t)p->size; return p; }
static void empty(struct queue *q) { for (AVPacket *p; (p = take(q));) av_packet_free(&p); }
static bool enough(void) {
    size_t bytes = vq.bytes + aq.bytes;
    if (bytes > 160u << 20) return true;                                /* badly mixed files must not take all of the memory */
    bool v = !has_painter || vq.n > 0, a = !has_singer || aq.n > 0;
    if (bytes > 32u << 20 && v && a) return true;
    return (!has_painter || vq.n > 100) && (!has_singer || aq.n > 100);
}
static void drop_shots(void) { for (int i = 0; i < nshots; i++) av_frame_free(&shots[i].f); nshots = 0; }

/* ---- subtitles ---- */
static void plain(char *d, const char *s) {         /* the text of a line in the format of ASS, without what says how it looks */
    for (int commas = 0; *s && commas < 8; s++) commas += *s == ',';
    for (; *s; s++) {
        if (*s == '{') { const char *e = strchr(s, '}'); if (e) { s = e; continue; } }
        if (*s == '\\' && (s[1] == 'N' || s[1] == 'n')) { *d++ = '\n'; s++; continue; }
        if (*s == '\\' && s[1] == 'h') { *d++ = ' '; s++; continue; }
        if (*s != '\r') *d++ = *s;
    }
    *d = 0;
}
static void read_text(AVPacket *p) {
    AVSubtitle sub;
    int got = 0;
    if (p->pts == AV_NOPTS_VALUE || avcodec_decode_subtitle2(tc, &sub, &got, p) < 0 || !got) return;
    double at = (double)p->pts * av_q2d(fmt->streams[ts]->time_base) - begin, len = (double)p->duration * av_q2d(fmt->streams[ts]->time_base);
    if (sub.end_display_time && sub.end_display_time != UINT32_MAX && len <= 0) len = sub.end_display_time / 1000.0;
    if (len <= 0) len = 5;
    for (unsigned i = 0; i < sub.num_rects; i++) {
        const char *s = sub.rects[i]->ass;
        char *t = s ? malloc(strlen(s) + 1) : NULL;
        if (!t) continue;
        plain(t, s);
        pthread_mutex_lock(&lock);
        bool known = !*t || nlines == TEXTS;
        for (int k = nlines - 1; k >= 0 && !known; k--) known = lines[k].from == at && !strcmp(lines[k].s, t); /* after a jump back the same ones come again */
        if (!known) lines[nlines++] = (struct line){at, at + len, t};
        pthread_mutex_unlock(&lock);
        if (known) free(t);
    }
    avsubtitle_free(&sub);
}
bool media_subtitle(char *out, int cap) {
    int n = 0;
    *out = 0;
    pthread_mutex_lock(&lock);
    if (open_ && info.text >= 0) {
        double t = clock_now();
        for (int i = 0; i < nlines; i++) if (t >= lines[i].from && t < lines[i].to && n < cap - 1) n += snprintf(out + n, (size_t)(cap - n), "%s%s", n ? "\n" : "", lines[i].s);
    }
    pthread_mutex_unlock(&lock);
    return n > 0;
}

/* ---- the thread that reads ---- */
static void *read_file_(void *x) {
    pthread_mutex_lock(&lock);
    while (!quit) {
        if (jump) {
            jump = false;
            double to = wanted;
            pthread_mutex_unlock(&lock);
            int64_t t = (int64_t)((to + begin) * AV_TIME_BASE);
            int e = avformat_seek_file(fmt, -1, INT64_MIN, t, t, 0);
            if (e < 0) e = avformat_seek_file(fmt, -1, INT64_MIN, t, INT64_MAX, AVSEEK_FLAG_ANY);
            pthread_mutex_lock(&lock);
            if (jump) continue;
            empty(&vq); empty(&aq);
            drop_shots();
            serial++;
            read_all = video_done = audio_done = false;
            pthread_cond_broadcast(&changed);
            continue;
        }
        if (read_all || enough()) { pthread_cond_wait(&changed, &lock); continue; }
        pthread_mutex_unlock(&lock);
        AVPacket *p = av_packet_alloc();
        int e = p ? av_read_frame(fmt, p) : AVERROR(ENOMEM);
        if (e >= 0 && p->stream_index == ts && tc) read_text(p);
        pthread_mutex_lock(&lock);
        if (e < 0) { av_packet_free(&p); if (e == AVERROR(EAGAIN)) continue; read_all = true; if (e != AVERROR_EOF) snprintf(trouble, sizeof trouble, "The file cannot be read to its end."); }
        else {
            struct queue *q = p->stream_index == vs && has_painter ? &vq : p->stream_index == as && has_singer ? &aq : NULL;
            if (jump || !q || !put(q, p)) av_packet_free(&p);
        }
        pthread_cond_broadcast(&changed);
    }
    pthread_mutex_unlock(&lock);
    return x;
}
/* The next packet of a queue, or NULL at the end of the file. -> false: the program ends, or there was a jump. */
static bool next(struct queue *q, uint32_t *mine, AVPacket **p, bool drained) {
    pthread_mutex_lock(&lock);
    while (!quit && *mine == serial && !(*p = take(q)) && !(read_all && !jump && !drained)) pthread_cond_wait(&changed, &lock);
    bool ok = !quit && *mine == serial;
    if (!ok && *p) av_packet_free(p);
    if (*p) pthread_cond_broadcast(&changed);
    pthread_mutex_unlock(&lock);
    return ok;
}

/* ---- the thread that makes pictures ---- */
static void *paint(void *x) {
    uint32_t mine = 0;
    AVFrame *f = av_frame_alloc(), *skipped = av_frame_alloc(); /* skipped: the last one before the place a jump goes to. Behind it there may be none */
    AVRational tb = fmt->streams[vs]->time_base;
    double skipped_at = 0, last = 0, step = info.rate > 0 ? 1 / info.rate : .04;
    bool drained = false;
    int late = 0;
    while (f && skipped && !quit) {
        AVPacket *p = NULL;
        if (!next(&vq, &mine, &p, drained)) {
            if (quit) break;
            pthread_mutex_lock(&lock); mine = serial; last = wanted - step; pthread_mutex_unlock(&lock);
            avcodec_flush_buffers(vc);
            av_frame_unref(skipped);
            drained = false; late = 0; vc->skip_frame = AVDISCARD_DEFAULT;
            continue;
        }
        if (avcodec_send_packet(vc, p) == AVERROR(EAGAIN)) { /* cannot happen: everything was fetched */ }
        if (!p) drained = true;
        av_packet_free(&p);
        while (avcodec_receive_frame(vc, f) >= 0) {
            double at = f->best_effort_timestamp == AV_NOPTS_VALUE ? last + step : (double)f->best_effort_timestamp * av_q2d(tb) - begin;
            last = at;
            pthread_mutex_lock(&lock);
            bool early = at + step * .5 < wanted;
            while (!quit && mine == serial && !early && nshots == PICTURES) pthread_cond_wait(&changed, &lock);
            if (quit || mine != serial) { av_frame_unref(f); pthread_mutex_unlock(&lock); break; }
            if (early) { av_frame_unref(skipped); av_frame_move_ref(skipped, f); skipped_at = at; pthread_mutex_unlock(&lock); continue; }
            av_frame_unref(skipped);
            if (playing && shown_serial == serial && at < clock_now() - .1) { if (++late > 8) vc->skip_frame = AVDISCARD_NONREF; } /* the computer is too slow: pictures no other one needs are left out */
            else { late = 0; vc->skip_frame = AVDISCARD_DEFAULT; }
            AVFrame *keep = av_frame_alloc();
            if (keep) { av_frame_move_ref(keep, f); shots[nshots++] = (struct shot){keep, at}; }
            av_frame_unref(f);
            pthread_mutex_unlock(&lock);
        }
        if (drained) {
            pthread_mutex_lock(&lock);
            AVFrame *keep;
            if (mine == serial && skipped->buf[0] && nshots < PICTURES && (keep = av_frame_alloc())) { av_frame_move_ref(keep, skipped); shots[nshots++] = (struct shot){keep, skipped_at}; }
            if (mine == serial) video_done = true;
            pthread_cond_broadcast(&changed);
            pthread_mutex_unlock(&lock);
        }
    }
    av_frame_free(&f); av_frame_free(&skipped);
    return x;
}

/* ---- the thread that makes sound ---- */
static void sound_gone(int e) { /* with the lock: the clock goes on without it */
    double t = clock_now();
    sound_dead = true;
    clock_set(t);
    snprintf(trouble, sizeof trouble, "%s", e == ENODEV ? "There is no sound device in this computer." : e == EACCES || e == EPERM ? "This program may not play sound. You can allow it in System Settings." : "The sound device cannot be used.");
}
static bool arriving(void) { return has_painter && !video_done && shown_serial != serial; } /* after a jump the sound waits for the first picture */
/* Hands over sound in small pieces, the first one after a pause in one of 80 ms: the device fills up with silence what it does not have when it begins.
 * n = 0: whatever is left. -> false: stop, there was a jump or the program ends */
static bool sing(int16_t (*s)[2], int n, uint32_t mine) {
    static int16_t out[RATE / 50 * 4 + 480][2];
    static int have;
    static uint32_t whose;
    bool last = !n;
    pthread_mutex_lock(&lock);
    if (whose != mine) { have = 0; whose = mine; }
    while (n > 0 || (last && have)) {
        while (!quit && mine == serial && !sound_dead && (!playing || arriving() || unheard() * RATE > AHEAD)) if (playing) wait_ms(8); else pthread_cond_wait(&changed, &lock);
        if (quit || mine != serial) { have = 0; pthread_mutex_unlock(&lock); return false; }
        if (sound_dead) { have = 0; break; }
        int k = n < 480 ? n : 480;
        double v = loud * loud;                     /* the ear hears it as even steps */
        for (int i = 0; i < k; i++) { out[have + i][0] = (int16_t)(s[i][0] * v); out[have + i][1] = (int16_t)(s[i][1] * v); }
        s += k; n -= k; have += k;
        if (!last && have < RATE / 50 * 4 && unheard() <= 0) continue;
        if (device < 0) device = open("/dev/audio", O_WRONLY);
        ssize_t e = device < 0 ? -1 : write(device, out, (size_t)have * 4); /* does not wait: there is room for three times as much */
        if (e < 0) { sound_gone(errno); have = 0; break; }
        if (!sung) { sung = true; sung_to = wanted; }
        sung_to += (double)have / RATE;
        have = 0;
    }
    pthread_mutex_unlock(&lock);
    return true;
}
static bool silence(double seconds, uint32_t mine) {
    static int16_t nothing[4800][2];
    for (int n = (int)(seconds * RATE); n > 0; n -= 4800) if (!sing(nothing, n < 4800 ? n : 4800, mine)) return false;
    return true;
}
static void *play_sound(void *x) {
    uint32_t mine = 0;
    AVFrame *f = av_frame_alloc();
    SwrContext *swr = NULL;
    AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO, from = {0};
    int from_rate = 0, from_format = -1, cap = 0;
    int16_t (*buf)[2] = NULL;
    double at = 0;                                  /* the time of the next sample that is handed over */
    bool drained = false;
    while (f && !quit) {
        AVPacket *p = NULL;
        if (!next(&aq, &mine, &p, drained)) {
            if (quit) break;
            pthread_mutex_lock(&lock); mine = serial; at = wanted; pthread_mutex_unlock(&lock);
            avcodec_flush_buffers(ac);
            swr_free(&swr);
            drained = false;
            continue;
        }
        avcodec_send_packet(ac, p);
        if (!p) drained = true;
        av_packet_free(&p);
        bool go = true;
        while (go && avcodec_receive_frame(ac, f) >= 0) {
            if (f->sample_rate <= 0 || f->ch_layout.nb_channels <= 0) continue;
            if (!swr || from_rate != f->sample_rate || from_format != f->format || av_channel_layout_compare(&from, &f->ch_layout)) {
                swr_free(&swr);
                AVChannelLayout in = {0};
                if (f->ch_layout.order == AV_CHANNEL_ORDER_UNSPEC) av_channel_layout_default(&in, f->ch_layout.nb_channels); else av_channel_layout_copy(&in, &f->ch_layout);
                int e = swr_alloc_set_opts2(&swr, &stereo, AV_SAMPLE_FMT_S16, RATE, &in, f->format, f->sample_rate, 0, NULL);
                if (e < 0 || swr_init(swr) < 0) swr_free(&swr);
                av_channel_layout_uninit(&in);
                from_rate = f->sample_rate; from_format = f->format; av_channel_layout_copy(&from, &f->ch_layout);
                if (!swr) continue;
            }
            int room = swr_get_out_samples(swr, f->nb_samples);
            if (room > cap) { void *b = realloc(buf, (size_t)room * 4); if (!b) continue; buf = b; cap = room; }
            int64_t delay = swr_get_delay(swr, RATE);
            int n = swr_convert(swr, (uint8_t *[]){(uint8_t *)buf}, room, (const uint8_t **)f->extended_data, f->nb_samples), skip = 0;
            if (n <= 0) continue;
            if (f->best_effort_timestamp != AV_NOPTS_VALUE) {
                double t = (double)f->best_effort_timestamp * av_q2d(fmt->streams[as]->time_base) - begin - (double)delay / RATE, gap = t - at;
                if (gap > 30) { pthread_mutex_lock(&lock); if (mine == serial && !sound_dead) { sung = true; sung_to = t; } pthread_mutex_unlock(&lock); at = t; } /* the time stamps jump, not the sound */
                else if (gap > .04) { go = silence(gap, mine); at = t; }
                else if (gap < -.04 && gap > -30) skip = (int)(-gap * RATE); /* before the place that was asked for, or twice */
            }
            if (skip >= n) continue;
            if (go) go = sing(buf + skip, n - skip, mine);
            at += (double)(n - skip) / RATE;
        }
        av_frame_unref(f);
        if (drained && go) go = sing(NULL, 0, mine);
        if (drained && go) {
            pthread_mutex_lock(&lock);
            while (!quit && mine == serial && !sound_dead && unheard() > 0) wait_ms(8);
            if (!quit && mine == serial) { double t = clock_now(); audio_done = true; clock_set(t); } /* pictures that are left follow the clock of the computer */
            pthread_cond_broadcast(&changed);
            pthread_mutex_unlock(&lock);
        }
    }
    swr_free(&swr);
    free(buf);
    av_channel_layout_uninit(&from);
    av_frame_free(&f);
    return x;
}

/* ---- pictures for the window ---- */
static void look_at_end(void) { /* with the lock */
    if (!open_ || !playing || jump || !read_all) return;
    if ((has_painter && (!video_done || nshots)) || (has_singer && !audio_done)) return;
    if (!has_painter && !has_singer) return;
    clock_set(info.length > 0 ? info.length : clock_now());
    playing = false; ended = true;
}
bool media_new_picture(void) {
    pthread_mutex_lock(&lock);
    if (open_ && has_painter && !jump) {
        double t = clock_now(), at = 0;
        int k = 0;                                  /* so many have had their time */
        while (k < nshots && (shots[k].at <= t + .004 || (!k && shown_serial != serial))) k++;
        if (k) {
            av_frame_free(&now_shown);
            now_shown = shots[k - 1].f; at = shots[k - 1].at;
            for (int i = 0; i < k - 1; i++) av_frame_free(&shots[i].f);
            memmove(shots, shots + k, (size_t)(nshots - k) * sizeof *shots);
            nshots -= k; dropped += k - 1; count++;
            if (shown_serial != serial) { if (!by_sound()) clock_set(playing ? at : wanted); } else if (playing) apart = t - at; /* a jump takes a while; the time begins when it has arrived */
            shown_serial = serial;
            fresh = true;
            pthread_cond_broadcast(&changed);
        }
    }
    look_at_end();
    bool f = fresh;
    pthread_mutex_unlock(&lock);
    return f;
}
static int turned;                                  /* quarter turns to the right */
bool media_picture(uint32_t *px, int stride, int w, int h) {
    static struct SwsContext *sws;
    static uint32_t *side;
    static size_t side_n;
    if (w <= 0 || h <= 0) return false;
    pthread_mutex_lock(&lock);
    AVFrame *f = open_ && now_shown ? av_frame_clone(now_shown) : NULL;
    if (f) fresh = false;
    pthread_mutex_unlock(&lock);
    if (!f) return false;
    if (!sws && (sws = sws_alloc_context())) { sws->flags = SWS_BILINEAR | SWS_ACCURATE_RND; sws->threads = av_cpu_count() > 4 ? 4 : av_cpu_count(); }
    AVFrame *o = av_frame_alloc();
    bool flip = turned & 1, ok = false;
    if (flip && side_n < (size_t)w * (size_t)h) { free(side); side_n = (size_t)w * (size_t)h; if (!(side = malloc(side_n * 4))) side_n = 0; }
    if (sws && o && (!flip || side)) {
        if (f->colorspace == AVCOL_SPC_UNSPECIFIED && !(av_pix_fmt_desc_get(f->format)->flags & AV_PIX_FMT_FLAG_RGB)) f->colorspace = f->height >= 720 ? AVCOL_SPC_BT709 : AVCOL_SPC_SMPTE170M; /* as it is usual where nothing is said */
        o->format = AV_PIX_FMT_BGR0; o->width = flip ? h : w; o->height = flip ? w : h;
        o->data[0] = (uint8_t *)(flip ? side : px); o->linesize[0] = (flip ? h : stride) * 4;
        ok = sws_scale_frame(sws, o, f) >= 0;
        if (ok) for (int y = 0; y < h; y++) {
            uint32_t *d = px + y * stride;
            if (turned == 1) for (int i = 0; i < w; i++) d[i] = side[(size_t)(w - 1 - i) * (size_t)h + (size_t)y];
            if (turned == 3) for (int i = 0; i < w; i++) d[i] = side[(size_t)i * (size_t)h + (size_t)(h - 1 - y)];
            for (int i = 0; i < w; i++) d[i] |= 0xFF000000;
        }
        if (ok && turned == 2) for (int y = 0; y < (h + 1) / 2; y++) for (int i = 0; i < w; i++) {
            uint32_t *a = px + y * stride + i, *b = px + (h - 1 - y) * stride + (w - 1 - i), c = *a;
            if (y * 2 + 1 == h && i >= w / 2) break;
            *a = *b; *b = c;
        }
    }
    av_frame_free(&o);
    av_frame_free(&f);
    return ok;
}

/* ---- what the window asks for ---- */
static const char *codec_name(enum AVCodecID id) {
    static const struct { enum AVCodecID id; const char *name; } known[] = {
        {AV_CODEC_ID_H264, "H.264"}, {AV_CODEC_ID_HEVC, "H.265"}, {AV_CODEC_ID_AV1, "AV1"}, {AV_CODEC_ID_VP8, "VP8"}, {AV_CODEC_ID_VP9, "VP9"}, {AV_CODEC_ID_MPEG4, "MPEG-4"}, {AV_CODEC_ID_MPEG2VIDEO, "MPEG-2"}, {AV_CODEC_ID_MPEG1VIDEO, "MPEG-1"},
        {AV_CODEC_ID_THEORA, "Theora"}, {AV_CODEC_ID_MJPEG, "Motion JPEG"}, {AV_CODEC_ID_AAC, "AAC"}, {AV_CODEC_ID_MP3, "MP3"}, {AV_CODEC_ID_OPUS, "Opus"}, {AV_CODEC_ID_VORBIS, "Vorbis"}, {AV_CODEC_ID_FLAC, "FLAC"}, {AV_CODEC_ID_AC3, "Dolby Digital"},
        {AV_CODEC_ID_EAC3, "Dolby Digital Plus"}, {AV_CODEC_ID_DTS, "DTS"}, {AV_CODEC_ID_ALAC, "Apple Lossless"}, {AV_CODEC_ID_WMAV1, "WMA"}, {AV_CODEC_ID_WMAV2, "WMA"}, {AV_CODEC_ID_WMAPRO, "WMA Pro"}, {AV_CODEC_ID_WMALOSSLESS, "WMA Lossless"}, {AV_CODEC_ID_WMV1, "WMV"}, {AV_CODEC_ID_WMV2, "WMV"}, {AV_CODEC_ID_WMV3, "WMV"}, {AV_CODEC_ID_VC1, "VC-1"},
        {AV_CODEC_ID_WAVPACK, "WavPack"}, {AV_CODEC_ID_APE, "Monkey's Audio"}, {AV_CODEC_ID_TTA, "True Audio"}, {AV_CODEC_ID_MP2, "MP2"}, {AV_CODEC_ID_PRORES, "ProRes"}, {AV_CODEC_ID_AMR_NB, "AMR"}, {AV_CODEC_ID_AMR_WB, "AMR"},
    };
    for (size_t i = 0; i < sizeof known / sizeof *known; i++) if (known[i].id == id) return known[i].name;
    return id >= AV_CODEC_ID_FIRST_AUDIO && id < AV_CODEC_ID_ADPCM_IMA_QT ? "PCM" : avcodec_get_name(id);
}
static const char *file_kind(const char *n) {       /* the names FFmpeg has for the kinds of files are lists */
    static const char *const known[][2] = {{"mov,", "MP4"}, {"matroska,", "Matroska"}, {"avi", "AVI"}, {"ogg", "Ogg"}, {"mp3", "MP3"}, {"flac", "FLAC"}, {"wav", "WAV"}, {"mpegts", "MPEG-TS"}, {"mpeg", "MPEG"}, {"flv", "Flash"}, {"asf", "Windows Media"}, {"gif", "GIF"}, {"aiff", "AIFF"}, {"aac", "AAC"}, {"ac3", "Dolby Digital"}, {"eac3", "Dolby Digital Plus"}, {"dts", "DTS"}, {"wv", "WavPack"}, {"ape", "Monkey's Audio"}, {"tta", "True Audio"}, {"amr", "AMR"}, {"caf", "CAF"}, {"au", "AU"}, {"dv", "DV"}};
    for (size_t i = 0; i < sizeof known / sizeof *known; i++) if (!strncmp(n, known[i][0], strlen(known[i][0]))) return known[i][1];
    return n;
}
static AVCodecContext *codec_open(int stream, int threads) {
    const AVCodec *c = avcodec_find_decoder(fmt->streams[stream]->codecpar->codec_id);
    AVCodecContext *x = c ? avcodec_alloc_context3(c) : NULL;
    if (!x) return NULL;
    x->pkt_timebase = fmt->streams[stream]->time_base;
    x->thread_count = threads;
    if (avcodec_parameters_to_context(x, fmt->streams[stream]->codecpar) < 0 || avcodec_open2(x, c, NULL) < 0) avcodec_free_context(&x);
    return x;
}
static void tag(char *to, size_t cap, AVDictionary *a, AVDictionary *b, const char *key) {
    const AVDictionaryEntry *e = av_dict_get(a, key, NULL, 0);
    if (!e) e = av_dict_get(b, key, NULL, 0);
    snprintf(to, cap, "%s", e ? e->value : "");
}
static void name_of(char to[64], int stream, int nth) {
    AVDictionary *m = fmt->streams[stream]->metadata;
    char title[48], lang[16];
    tag(title, sizeof title, m, NULL, "title"); tag(lang, sizeof lang, m, NULL, "language");
    if (*title) snprintf(to, 64, "%s", title); else if (*lang && strcmp(lang, "und")) snprintf(to, 64, "%d: %s", nth + 1, lang); else snprintf(to, 64, "Track %d", nth + 1);
}
static void use_streams(void) { for (unsigned i = 0; i < fmt->nb_streams; i++) fmt->streams[i]->discard = (int)i == vs || (int)i == as || (int)i == ts ? AVDISCARD_DEFAULT : AVDISCARD_ALL; }
static void stop_threads(void) {
    pthread_mutex_lock(&lock);
    quit = true;
    pthread_cond_broadcast(&changed);
    pthread_mutex_unlock(&lock);
    pthread_join(reader, NULL);
    if (has_painter) pthread_join(painter, NULL);
    if (has_singer) pthread_join(singer, NULL);
    quit = false;
}
static bool start_threads(void) {
    bool p = vc != NULL, s = ac != NULL;
    has_painter = has_singer = false;
    pthread_mutex_lock(&lock);                      /* they wait until all of them are there */
    if (p) has_painter = !pthread_create(&painter, NULL, paint, NULL);
    if (s) has_singer = !pthread_create(&singer, NULL, play_sound, NULL);
    bool ok = p == has_painter && s == has_singer && !pthread_create(&reader, NULL, read_file_, NULL);
    if (!ok) { quit = true; pthread_cond_broadcast(&changed); }
    pthread_mutex_unlock(&lock);
    if (ok) return true;
    if (has_painter) pthread_join(painter, NULL);
    if (has_singer) pthread_join(singer, NULL);
    has_painter = has_singer = quit = false;
    return false;
}
static void clean(void) {
    drop_shots(); empty(&vq); empty(&aq);
    av_frame_free(&now_shown);
    avcodec_free_context(&vc); avcodec_free_context(&ac); avcodec_free_context(&tc);
    avformat_close_input(&fmt);
    for (int i = 0; i < nlines; i++) free(lines[i].s);
    if (device >= 0) close(device);
    device = -1;
    vs = as = ts = -1;
    nlines = count = dropped = turned = 0;
    serial = 0; shown_serial = ~0u;
    jump = read_all = video_done = audio_done = sung = sound_dead = playing = ended = fresh = has_painter = has_singer = false;
    wanted = begin = apart = 0;
    *trouble = 0;
    clock_set(0);
    memset(&info, 0, sizeof info);
    info.text = -1;
}
void media_close(void) { if (open_) { stop_threads(); open_ = false; } clean(); }
bool media_is_open(void) { return open_; }
const char *media_open(const char *path) {
    static char why[200];
    char name[4200];
    media_close();
    av_log_set_level(AV_LOG_QUIET);
    snprintf(name, sizeof name, "file:%s", path);   /* a name with a colon is no address */
    int e = avformat_open_input(&fmt, name, NULL, NULL);
    if (e >= 0) e = avformat_find_stream_info(fmt, NULL);
    if (e < 0) {
        clean();
        if (e == AVERROR_INVALIDDATA || e == AVERROR_EOF) return "This is not a film or a piece of music this program can play.";
        snprintf(why, sizeof why, "The file cannot be opened: %s.", av_err2str(e));
        return why;
    }
    begin = fmt->start_time == AV_NOPTS_VALUE ? 0 : (double)fmt->start_time / AV_TIME_BASE;
    info.length = fmt->duration > 0 ? (double)fmt->duration / AV_TIME_BASE : 0;
    for (unsigned i = 0; i < fmt->nb_streams; i++) {
        AVStream *st = fmt->streams[i];
        if (st->codecpar->codec_type == AVMEDIA_TYPE_AUDIO && info.tracks < 8) { sounds[info.tracks] = (int)i; name_of(info.track_name[info.tracks], (int)i, info.tracks); info.tracks++; }
        const AVCodecDescriptor *d = avcodec_descriptor_get(st->codecpar->codec_id);
        if (st->codecpar->codec_type == AVMEDIA_TYPE_SUBTITLE && info.texts < 8 && d && d->props & AV_CODEC_PROP_TEXT_SUB && avcodec_find_decoder(d->id)) { texts[info.texts] = (int)i; name_of(info.text_name[info.texts], (int)i, info.texts); info.texts++; }
    }
    vs = av_find_best_stream(fmt, AVMEDIA_TYPE_VIDEO, -1, -1, NULL, 0);
    as = av_find_best_stream(fmt, AVMEDIA_TYPE_AUDIO, -1, vs, NULL, 0);
    int cpus = av_cpu_count(), strange = -1;
    if (vs >= 0) {
        AVStream *st = fmt->streams[vs];
        info.cover = st->disposition & AV_DISPOSITION_ATTACHED_PIC;
        if (!(vc = codec_open(vs, info.cover ? 1 : cpus < 8 ? cpus : 8))) { strange = vs; vs = -1; info.cover = false; }
        else {
            const AVPacketSideData *m = av_packet_side_data_get(st->codecpar->coded_side_data, st->codecpar->nb_coded_side_data, AV_PKT_DATA_DISPLAYMATRIX);
            double angle = m && m->size >= 36 ? av_display_rotation_get((const int32_t *)m->data) : 0;
            turned = angle == angle ? (int)(-angle / 90 + (angle > 0 ? -.5 : .5)) & 3 : 0;
            AVRational a = av_guess_sample_aspect_ratio(fmt, st, NULL);
            int w = st->codecpar->width, h = st->codecpar->height;
            if (a.num > 0 && a.den > 0) w = (int)av_rescale(w, a.num, a.den);
            info.width = turned & 1 ? h : w; info.height = turned & 1 ? w : h;
            info.video = !info.cover && w > 0 && h > 0;
            info.rate = av_q2d(av_guess_frame_rate(fmt, st, NULL));
            if (!(info.rate > 0 && info.rate < 1000)) info.rate = 25;
        }
    }
    if (as >= 0 && !(ac = codec_open(as, 1))) { strange = as; as = -1; }
    info.sound = ac != NULL;
    for (int i = 0; i < info.tracks; i++) if (sounds[i] == as) info.track = i;
    if (!info.video && !info.sound) {
        if (strange >= 0) snprintf(why, sizeof why, "It is in the format %s, which this program does not know.", codec_name(fmt->streams[strange]->codecpar->codec_id));
        else snprintf(why, sizeof why, "There is no film and no music in this file.");
        clean();
        return why;
    }
    if (strange >= 0) snprintf(trouble, sizeof trouble, "The %s is in the format %s, which this program does not know.", fmt->streams[strange]->codecpar->codec_type == AVMEDIA_TYPE_VIDEO ? "picture" : "sound", codec_name(fmt->streams[strange]->codecpar->codec_id));
    int n = snprintf(info.kind, sizeof info.kind, "%s", file_kind(fmt->iformat->name));
    if (info.video) n += snprintf(info.kind + n, sizeof info.kind - (size_t)n, ", %s, %d × %d", codec_name(fmt->streams[vs]->codecpar->codec_id), info.width, info.height);
    if (info.sound && strcmp(info.kind, codec_name(fmt->streams[as]->codecpar->codec_id))) snprintf(info.kind + n, sizeof info.kind - (size_t)n, ", %s", codec_name(fmt->streams[as]->codecpar->codec_id));
    AVDictionary *more = as >= 0 ? fmt->streams[as]->metadata : NULL;
    tag(info.title, sizeof info.title, fmt->metadata, more, "title");
    tag(info.artist, sizeof info.artist, fmt->metadata, more, "artist");
    if (info.cover) {                               /* the picture is there at once, and no thread is needed for it */
        AVFrame *f = av_frame_alloc();
        AVPacket *p = av_packet_clone(&fmt->streams[vs]->attached_pic);
        if (f && p && avcodec_send_packet(vc, p) >= 0 && avcodec_send_packet(vc, NULL) >= 0 && avcodec_receive_frame(vc, f) >= 0) { now_shown = f; f = NULL; fresh = true; info.width = now_shown->width; info.height = now_shown->height; } else info.cover = false;
        av_frame_free(&f); av_packet_free(&p);
        avcodec_free_context(&vc);
        vs = -1;
    }
    use_streams();
    if (!start_threads()) { clean(); return "There is not enough memory."; }
    open_ = true;
    return NULL;
}
const struct media_info *media_info(void) { return &info; }
bool media_playing(void) { return playing; }
bool media_ended(void) { return ended; }
double media_time(void) {
    pthread_mutex_lock(&lock);
    double t = open_ ? jump || (shown_serial != serial && has_painter && !video_done) ? wanted : clock_now() : 0;
    pthread_mutex_unlock(&lock);
    return t < 0 ? 0 : info.length > 0 && t > info.length ? info.length : t;
}
static void go_to(double t) {                       /* with the lock */
    wanted = t < 0 ? 0 : info.length > 0 && t > info.length - .1 ? info.length > .1 ? info.length - .1 : 0 : t;
    jump = true; ended = sung = false;
    audio_done = false;
    clock_set(wanted);
    pthread_cond_broadcast(&changed);
}
void media_play(bool on) {
    pthread_mutex_lock(&lock);
    if (open_ && on != playing) {
        if (on && ended) go_to(0);
        clock_set(clock_now());
        playing = on;
        pthread_cond_broadcast(&changed);
    }
    pthread_mutex_unlock(&lock);
}
void media_seek(double to) { pthread_mutex_lock(&lock); if (open_) go_to(to); pthread_mutex_unlock(&lock); }
void media_volume(int percent) { pthread_mutex_lock(&lock); loud = percent / 100.0; pthread_mutex_unlock(&lock); }
/* Another sound or other subtitles: the threads are started again at the same place. */
static void change(int sound, int text) {
    if (!open_) return;
    double t = media_time();
    bool was = playing;
    stop_threads();
    if (sound != info.track) {
        AVCodecContext *x = codec_open(sounds[sound], 1);
        if (x) { avcodec_free_context(&ac); ac = x; as = sounds[sound]; info.track = sound; } else snprintf(trouble, sizeof trouble, "This sound is in a format this program does not know.");
    }
    if (text != info.text) {
        for (int i = 0; i < nlines; i++) free(lines[i].s);
        nlines = 0;
        avcodec_free_context(&tc);
        ts = -1; info.text = -1;
        if (text >= 0 && (tc = codec_open(texts[text], 1))) { ts = texts[text]; info.text = text; }
    }
    use_streams();
    empty(&vq); empty(&aq); drop_shots();
    if (vc) avcodec_flush_buffers(vc);
    if (ac) avcodec_flush_buffers(ac);
    serial = 0; shown_serial = ~0u;                 /* new threads begin to count at 0 */
    go_to(t);
    playing = was;
    if (!start_threads()) { open_ = false; clean(); }
}
void media_track(int i) { if (i >= 0 && i < info.tracks && i != info.track) change(i, info.text); }
void media_text(int i) { if (i >= -1 && i < info.texts && i != info.text) change(info.track, i); }
const char *media_trouble(void) { return *trouble ? trouble : NULL; }
void media_numbers(int *s, int *d, double *a) { pthread_mutex_lock(&lock); *s = count; *d = dropped; *a = apart; pthread_mutex_unlock(&lock); }
