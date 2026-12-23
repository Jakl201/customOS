/* A field for program text and other long texts: undo, search and replace, wrapping, syntax colours, marks beside the lines.
 *   static struct code c;  code_new(&c);  code_set(&c, text, length);  code_lang(&c, "main.c");  and in every frame ui_code(u, r, &c);
 * The text is c.t with c.len bytes and always ends with 0. Change it only with the functions here. */
#pragma once
#include <gui.h>

struct code_row { int at, num; u8 st; };                   /* start of a screen row; line number, 0 = continues the row above; state of the highlighter */
struct code_edit { int pos, del, ins; char *text; int cur; }; /* text = deleted bytes followed by inserted bytes */
enum { CODE_SHOW = 1, CODE_CENTRE };                       /* follow: bring the cursor into view */
enum { CODE_BREAK = 1, CODE_HERE = 2, CODE_ERROR = 4, CODE_WARNING = 8 }; /* marks beside a line */
struct code {
    char *t; int len, cap, ver;                             /* ver counts the changes */
    int cur, anchor, want, offx, offy, follow;              /* the cursor; the other end of the selection */
    int cell; bool numbers, wrap, colours;      /* width of a character: 6 to 16 */
    int under;                                              /* so far above its place the text may be seen, below a toolbar */
    int (*marks)(void *arg, int line); void *marks_arg;     /* CODE_*; with it a click beside the text is reported */
    struct code_row *rw; int nr, rcap, lines, wide, cols, mono; /* rows, lines, width of the widest row, columns to wrap at (0 = never) */
    const struct lang *lang;
    struct code_edit *un; int nun, unpos, uncap, saved_at; bool merge;
    char find[128], repl[128], last[128]; int *hit, nhit, hcap, seen; bool finding;
    bool drag; u64 typed; int failed;                       /* failed: an error since the last look at it, for example -ENOMEM */
};
void code_new(struct code *d);
void code_free(struct code *d);
void code_set(struct code *d, const char *s, int n);       /* another text; forgets what could be undone */
void code_lang(struct code *d, const char *path);          /* the colours for files with this name */
bool code_dirty(const struct code *d);                     /* changed since code_saved */
void code_saved(struct code *d);
int  ui_code(struct ui *u, struct rect r, struct code *d); /* -> the line beside which has been clicked, if there are marks; otherwise 0 */

void code_place(struct code *d, int at);                    /* the cursor, without a selection */
void code_goto(struct code *d, int line);                   /* line 1 is the first one */
int  code_line(const struct code *d, int at), code_line_start(const struct code *d, int at), code_column(const struct code *d, int from, int to);
int  code_next(const struct code *d, int at), code_row(const struct code *d, int at);
void code_insert(struct code *d, const char *s, int n);    /* instead of the selection */
void code_replace(struct code *d, int pos, int del, const char *ins, int n);
void code_undo(struct code *d);
void code_redo(struct code *d);
void code_index(struct code *d);                            /* after a change of colours */
void code_look(struct code *d);                             /* looks up d->find again if needed; d->nhit is the number of places */
int  code_hit(const struct code *d, int at);
bool code_on_hit(const struct code *d);
void code_find(struct code *d, int dir);                    /* 1 next, -1 previous, 0 while typing: the first one from the selection on */
void code_find_selection(struct code *d);                   /* opens the search with what is selected */
void code_replace_one(struct code *d);
int  code_replace_all(struct code *d);                      /* a single step to undo -> how many */
