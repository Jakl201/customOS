/* Projects: an application together with its sources. The folder has app.conf (docs/APPLICATIONS.md), src/ with .c and .h files, and
 * test/ with programs that end with 0 when all is well. What a project is built into lies beside them, so the folder can be started as it is. */
#pragma once
#include <gui.h>

struct project { char dir[PATH_MAX]; struct appinfo app; bool window; }; /* window: src uses gui.h; otherwise it belongs into a terminal */
struct template { char id[24], name[32], desc[128]; bool example; }; /* example: something finished to learn from and to change */
struct compiler_note { char file[PATH_MAX], text[256]; int line, col; bool error; };

int  project_templates(struct template *out, int max);     /* the examples come last */
const char *project_new(const char *template, const char *folder, const char *name, char *dir, size_t cap); /* NULL, or what is wrong; dir: where it is */
const char *project_open(const char *dir, struct project *p);
int  project_sources(const struct project *p, const char *sub, char (*out)[96], int max); /* paths below the project; sub: "src" or "test" */
int  project_compile(const struct project *p, const char *test, int output); /* starts xcc -> pid; output: gets its messages. test: such a program instead */
void project_test_program(const struct project *p, const char *test, char *out, size_t cap); /* what it is compiled into */
bool compiler_note(const char *line, const struct project *p, struct compiler_note *out); /* FILE:LINE:COLUMN: error: TEXT */
