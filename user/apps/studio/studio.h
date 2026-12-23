/* Studio: the development application. work.c does the work (files, building, running, debugging), main.c shows it. */
#pragma once
#include <project.h>
#include <debug.h>
#include <code.h>

#define MAX_FILES 64
struct file { char path[PATH_MAX]; struct code c; bool loaded; int lines, line; i64 mtime; };
struct brk { char file[PATH_MAX]; int line; };
struct note { char file[PATH_MAX], text[200]; int line, col; u8 kind; }; /* NOTE_* */
enum { NOTE_ERROR, NOTE_WARNING, NOTE_FOUND, NOTE_INFO };
enum { PANEL_NONE, PANEL_NOTES, PANEL_OUTPUT, PANEL_DEBUG };
enum { IDLE, BUILDING, RUNNING, DEBUGGING };

extern struct project proj;
extern bool have;                       /* a project is open */
extern struct file files[MAX_FILES];
extern int nfiles, now_;                /* now_: the file that is shown, -1: none */
extern struct brk brks[64];
extern int nbrks;
extern struct note notes[400];
extern int nnotes, errors;
extern char notes_title[64];
extern char *out; extern int nout;      /* what the program or the compiler has written */
extern int state, panel;
extern struct dbg *dbg;
extern struct dbg_frame frames[64];
extern int nframes, frame_;
extern char status[160], failure[400];

const char *open_project(const char *dir);
void close_project(void);
void list_files(void);
int  open_file(const char *path, int line);      /* -> its number, line 0: where it was */
bool save_all(void);
bool unsaved(void);
void build(int then);                   /* IDLE, RUNNING or DEBUGGING */
void stop_program(void);
void send_input(const char *line);
void debug_go(int how);                 /* 'c' continue, 'n' over, 's' into, 'o' out, 'p' pause */
void choose_frame(int i);
void toggle_break(const char *file, int line);
int  marks(void *file, int line);
void search(const char *folder, const char *word, bool whole); /* fills the notes */
void work_tick(void);
void work_input(int fd);
