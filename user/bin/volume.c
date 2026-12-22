/* volume: Show or change the volume. volume [0-100, mute or unmute] */
#include <gui.h>

int main(int argc, char **argv) {
    struct audioinfo a;
    if (SC(audio, AUDIO_INFO, &a) || !a.present) die("volume: there is no sound device");
    if (argc > 1) {
        if (!strcmp(argv[1], "mute") || !strcmp(argv[1], "unmute")) SC(audio, AUDIO_MUTE, argv[1][0] == 'm');
        else if (isdigit(argv[1][0])) { char v[8]; snprintf(v, sizeof v, "%d", MIN(atoi(argv[1]), 100)); SC(audio, AUDIO_VOLUME, atoi(v)); config_set("volume", v); }
        else die("usage: volume [0-100, mute or unmute]");
        desktop_send(GUI_RELOAD, 0, 0, 0);
        SC(audio, AUDIO_INFO, &a);
    }
    printf("%s: volume %u%%%s\n", a.device, a.volume, a.muted ? ", muted" : "");
    return 0;
}
