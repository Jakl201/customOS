/* Installing the live system on a drive. engine.c does the work, main.c is the window. */
#pragma once
#include <drives.h>

#define MIN_DRIVE (1000ull * 1000 * 1000)   /* what a drive has to have at least */
#define BUSY_FILE "/tmp/.installing"        /* exists while a drive is being written: the desktop does not switch the computer off then */
#define DONE_FILE "/tmp/.installed"         /* there is a copy of this session on a drive now */

enum { STEP_PLAN, STEP_ERASE, STEP_COPY, STEP_CHECK, STEP_START, STEPS };
enum { F_NONE, F_MEDIUM, F_MEMORY, F_FILE, F_SMALL, F_MANY, F_GONE, F_BUSY, F_WRITE, F_READ, F_FORGETS, F_CHANGING, F_INTERNAL };
struct job {
    struct drive target;
    bool keep;                  /* take over the files, settings and additional programs of this session */
    bool first;                 /* the computer starts Xevyron OS from now on when it is switched on */
    volatile int step, percent;
    volatile bool done;
    /* afterwards: */
    int why;                    /* F_*, 0: it is installed */
    char detail[PATH_MAX];      /* the file or place it is about */
    enum { UNTOUCHED, TRIED, ERASED } drive; /* TRIED: not even the first write has succeeded */
    int entry;                  /* 0: Xevyron OS is on the list of systems this computer can start; otherwise it has to be chosen by hand */
};
void install(struct job *j);
