/* @NAME@: loads an address. That can take seconds, so a thread does it; the window is told through a pipe, which app_run() watches. */
#include <code.h>

static struct code text;
static char address[256] = "http://", status[128] = "Only addresses with http://, there is no encryption yet";
static struct thread worker;
static bool busy;
static int done[2];
static struct { char url[1024]; u8 *body; size_t len; int code; u64 ms; } job; /* while busy is set it belongs to the thread */
static struct app app;

static void load(void *arg) {
    u64 t = clock_ms();
    job.code = http_get(job.url, sizeof job.url, &job.body, &job.len);
    job.ms = clock_ms() - t;
    write(done[1], "x", 1);
}
static void go(void) {
    if (busy) return;
    snprintf(job.url, sizeof job.url, "%s", address);
    job.body = NULL;
    busy = thread_start(&worker, load, NULL) >= 0;
    strlcpy(status, "Loading", sizeof status);
}
static void finished(int fd) {
    char c;
    read(fd, &c, 1);
    thread_join(&worker);
    busy = false;
    if (job.code < 0) strlcpy(status, error_text(job.code), sizeof status);
    else snprintf(status, sizeof status, "Status %d, %lu bytes in %lu ms", job.code, job.len, job.ms);
    code_set(&text, job.body ? (char *)job.body : "", job.body ? (int)strlen((char *)job.body) : 0);
    free(job.body);
    app_redraw();
}
static void frame(struct ui *u) {
    ui_edit_menu(u);
    ui_code(u, R(0, TOOL_H, u->w, u->h - TOOL_H - 28), &text);
    ui_header(u, u->w - 14, "", NULL);
    if (ui_search(u, R(88, 12, u->w - 190, 32), address, sizeof address, "Address") == 2) go();
    if (ui_button2(u, R(u->w - 92, 12, 78, 32), "Load", BTN_PRIMARY, !busy)) go();
    ui_status(u, R(0, u->h - 28, u->w, 28), status, busy ? "…" : "");
}
int main(void) {
    app = (struct app){.title = "@NAME@", .icon = "app:@ID@", .w = 760, .h = 520, .min_w = 420, .min_h = 260, .frame = frame, .on_fd = finished};
    if (pipe(done)) return 1;
    app.fds[app.nfds++] = done[0];
    code_new(&text);
    code_lang(&text, "x.html");
    return app_run(&app);
}
