/* @NAME@: an application with a window. frame() draws it and handles the input, whenever something has happened. */
#include <gui.h>

static char name[64];
static int count;

static void frame(struct ui *u) {
    char s[128];
    ui_titlebar(u, "@NAME@");

    ui_menu(u, "Counter");
    if (ui_command(u, "Count", "Ctrl+Plus", 0)) count++;
    if (ui_command(u, "Start Again", "Ctrl+R", count ? 0 : CMD_OFF)) count = 0;

    snprintf(s, sizeof s, *name ? "Hello, %s!" : "Hello! Who are you?", name);
    g_text_fit(&u->c, F_TITLE, R(20, TITLE_H + 16, u->w - 40, 30), s, T.text, 0);
    ui_field(u, R(u->w / 2 - 110, TITLE_H + 60, 220, 30), name, sizeof name, "Your name");

    snprintf(s, sizeof s, "Clicked %d times", count);
    if (ui_button2(u, R(u->w / 2 - 110, TITLE_H + 106, 220, 32), s, BTN_PRIMARY, true)) { count++; u->again = true; }
}

int main(void) {
    static struct app a = {.title = "@NAME@", .icon = "app:@ID@", .w = 420, .h = 220, .min_w = 320, .min_h = 200, .frame = frame};
    return app_run(&a);
}
