/* What the parts of this port share. window.c knows Xevyron OS, game.c and sound.c know Doom, music.c knows neither. */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define PIC_W 320
#define PIC_H 200
/* window.c -> the game */
bool port_key(int *down, unsigned char *key);        /* the next press or release, in the numbers of doomkeys.h */
bool port_closing(void);                             /* the user has closed the window */
bool port_focused(void);
void port_show(const uint32_t *px);                  /* a finished picture, PIC_W x PIC_H */
void port_title(const char *s);
void port_trouble(const char *text);                 /* shows a message instead of the game, and returns when the window is closed */
/* game.c -> the window */
void game_start(int argc, char **argv);              /* in a thread of its own; the program ends with it */
void settings_load(void);
bool game_typing(void);                              /* the menu is open: letters are letters */

/* music.c: MIDI files played with the instruments of a GENMIDI lump, on two-operator FM voices as on the sound cards of 1993 */
bool music_open(const uint8_t *genmidi, size_t n);
bool music_play(const uint8_t *midi, size_t n, bool again); /* the data have to stay until music_stop() */
void music_stop(void);
bool music_playing(void);
void music_render(float (*out)[2], int frames);      /* adds 48,000 frames per second */
