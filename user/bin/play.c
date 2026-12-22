/* play: Play WAV files, or a short chord to test the sound. */
#include <nova.h>

int main(int argc, char **argv) {
    struct audioinfo a;
    int r = 0;
    if (SC(audio, AUDIO_INFO, &a) || !a.present) die("play: there is no sound device");
    if (argc < 2) sound_play(SND_TEST);
    for (int i = 1; i < argc; i++) { int e = sound_wav(argv[i]); if (e) { fdprintf(2, "play: %s: %s\n", argv[i], e == -EINVAL ? "not a WAV file with 8, 16 or 24 bit" : strerror(e)); r = 1; } }
    do { sleep_ms(50); SC(audio, AUDIO_INFO, &a); } while (a.playing); /* until the last sample is out */
    return r;
}
