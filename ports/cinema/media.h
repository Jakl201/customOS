/* Between the window (window.c, with gui.h) and the player (media.c, with POSIX and FFmpeg). */
#pragma once
#include <stdbool.h>
#include <stdint.h>

struct media_info {
    bool video, cover, sound;       /* moving pictures; only one picture, the cover of music; something to hear */
    int width, height;              /* as it is shown: square pixels, turned the right way */
    double length;                  /* seconds, 0: not known */
    double rate;                    /* pictures per second */
    char kind[160];                 /* "MP4, H.264, 1920 × 1080, AAC" */
    char title[160], artist[160];
    int tracks, track;              /* kinds of sound to choose from, and the chosen one */
    int texts, text;                /* the same for subtitles; -1: none */
    char track_name[8][64], text_name[8][64];
};

const char *media_open(const char *path);           /* NULL, or what is wrong. Stands still at the beginning */
void   media_close(void);
bool   media_is_open(void);
const struct media_info *media_info(void);
void   media_play(bool on);
bool   media_playing(void);                         /* false also when the end was reached */
bool   media_ended(void);
double media_time(void);
void   media_seek(double to);
void   media_volume(int percent);
void   media_track(int i);                          /* another sound, from here on */
void   media_text(int i);                           /* other subtitles, -1: none */
bool   media_new_picture(void);                     /* there is another one to show than the last time media_picture() was called */
bool   media_picture(uint32_t *px, int stride, int w, int h); /* draws the present one in this size; false: there is none yet */
bool   media_subtitle(char *out, int cap);          /* what is said now, lines separated by \n; false: nothing */
const char *media_trouble(void);                    /* NULL, or why there is no sound or no further picture */
void   media_numbers(int *shown, int *dropped, double *apart); /* pictures so far; seconds between picture and sound, for the tests */
