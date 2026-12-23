/* Line symbols (24-unit grid) and full-colour icons (100-unit grid), both drawn as vectors at any size. */
#include <gui.h>

/* ---- symbols ----
 * Groups separated by ';' are strokes with round caps; a leading F fills the group, E cuts it out of what is there already.
 * M x y, L x y, Q x1 y1 x y, C x1 y1 x2 y2 x y, Z; O cx cy r = circle, A cx cy r from to = arc in degrees,
 * R x y w h r = rounded rectangle, G cx cy outer inner teeth = gear, * cx cy r = the Xevyron OS star. */
static const struct { const char *name, *d; } syms[] = {
    {"chevron.left", "M14.3 6.2L8.7 12L14.3 17.8"}, {"chevron.right", "M9.7 6.2L15.3 12L9.7 17.8"},
    {"chevron.down", "M6.2 9.4L12 15.2L17.8 9.4"}, {"chevron.up", "M6.2 14.6L12 8.8L17.8 14.6"}, {"chevron.updown", "M8.4 9.2L12 5.6L15.6 9.2;M8.4 14.8L12 18.4L15.6 14.8"},
    {"arrow.left", "M19 12L5 12;M10.8 6L4.8 12L10.8 18"}, {"arrow.right", "M5 12L19 12;M13.2 6L19.2 12L13.2 18"}, {"arrow.up", "M12 19L12 5;M6 10.8L12 4.8L18 10.8"},
    {"search", "O10.6 10.6 6;M15 15L19.8 19.8"}, {"plus", "M12 5L12 19;M5 12L19 12"}, {"minus", "M5 12L19 12"}, {"xmark", "M6.4 6.4L17.6 17.6;M17.6 6.4L6.4 17.6"}, {"check", "M5 12.8L9.8 17.4L19 6.8"},
    {"grid", "R4 4 6.8 6.8 1.8;R13.2 4 6.8 6.8 1.8;R4 13.2 6.8 6.8 1.8;R13.2 13.2 6.8 6.8 1.8"},
    {"list", "M9 6.2L20 6.2;M9 12L20 12;M9 17.8L20 17.8;FO5 6.2 1.3;FO5 12 1.3;FO5 17.8 1.3"},
    {"apps", "FO5.6 5.6 2;FO12 5.6 2;FO18.4 5.6 2;FO5.6 12 2;FO12 12 2;FO18.4 12 2;FO5.6 18.4 2;FO12 18.4 2;FO18.4 18.4 2"},
    {"ellipsis", "FO5.4 12 1.7;FO12 12 1.7;FO18.6 12 1.7"}, {"ellipsis.circle", "O12 12 8.6;FO8 12 1.25;FO12 12 1.25;FO16 12 1.25"},
    {"warning", "M10.6 5.2Q12 3 13.4 5.2L20.8 17.8Q22 20.2 19.4 20.2L4.6 20.2Q2 20.2 3.2 17.8Z;M12 9.6L12 13.8;FO12 16.9 1.15"},
    {"info", "O12 12 8.6;M12 11.2L12 16.4;FO12 7.9 1.25"}, {"help", "O12 12 8.6;M9.4 9.6Q9.6 7.2 12 7.2Q14.6 7.2 14.6 9.5Q14.6 11.2 12 12.4L12 13.6;FO12 16.6 1.2"},
    {"house", "M3.8 11.6L12 4.4L20.2 11.6;M6 9.8L6 19.4L18 19.4L18 9.8;M10 19.4L10 13.8L14 13.8L14 19.4"},
    {"desktop", "R3.2 4.6 17.6 12 2.2;M12 16.6L12 19.8;M8.2 19.8L15.8 19.8"},
    {"doc", "M13.4 3.4L7.6 3.4Q5.8 3.4 5.8 5.2L5.8 18.8Q5.8 20.6 7.6 20.6L16.4 20.6Q18.2 20.6 18.2 18.8L18.2 8.2Z;M13.4 3.4L13.4 8.2L18.2 8.2"},
    {"doc.text", "M13.4 3.4L7.6 3.4Q5.8 3.4 5.8 5.2L5.8 18.8Q5.8 20.6 7.6 20.6L16.4 20.6Q18.2 20.6 18.2 18.8L18.2 8.2Z;M13.4 3.4L13.4 8.2L18.2 8.2;M9 12.4L15 12.4;M9 16.2L15 16.2"},
    {"folder", "M3.4 7.4Q3.4 5.6 5.2 5.6L8.8 5.6L11 7.8L18.8 7.8Q20.6 7.8 20.6 9.6L20.6 17Q20.6 18.8 18.8 18.8L5.2 18.8Q3.4 18.8 3.4 17Z"},
    {"folder.plus", "M3.4 7.4Q3.4 5.6 5.2 5.6L8.8 5.6L11 7.8L18.8 7.8Q20.6 7.8 20.6 9.6L20.6 17Q20.6 18.8 18.8 18.8L5.2 18.8Q3.4 18.8 3.4 17Z;M12 10.4L12 16.2;M9.1 13.3L14.9 13.3"},
    {"photo", "R3.2 4.8 17.6 14.4 2.8;O8.4 9.6 1.5;M3.8 16.8L8.6 12.6L12.6 16.2L15.6 13.6L20.2 17.4"},
    {"download", "O12 12 8.6;M12 7.4L12 15.6;M8.6 12.4L12 15.8L15.4 12.4"},
    {"trash", "M4.6 6.6L19.4 6.6;M9.2 6.4L9.6 4.2L14.4 4.2L14.8 6.4;M6.4 6.8L7.2 18.6Q7.4 20.4 9 20.4L15 20.4Q16.6 20.4 16.8 18.6L17.6 6.8;M10.2 10.2L10.5 16.8;M13.8 10.2L13.5 16.8"},
    {"drive", "R3.2 12.4 17.6 6.6 2;M3.6 13.4L6.2 6.6Q6.6 5.4 7.8 5.4L16.2 5.4Q17.4 5.4 17.8 6.6L20.4 13.4;FO17.2 15.7 1.05"},
    {"clock", "O12 12 8.6;M12 7L12 12.2L15.4 14.2"}, {"gear", "G12 12 9.4 7.2 8;O12 12 3"},
    {"sidebar", "R3.2 4.8 17.6 14.4 2.8;M9.4 4.8L9.4 19.2;M5.7 8.4L6.9 8.4;M5.7 11.2L6.9 11.2"},
    {"speaker.0", "FM3.4 9.6Q3.4 9 4 9L6.8 9L10.6 5.6Q11.6 4.8 11.6 6.2L11.6 17.8Q11.6 19.2 10.6 18.4L6.8 15L4 15Q3.4 15 3.4 14.4Z;M15.6 9.4L20.8 14.6;M20.8 9.4L15.6 14.6"},
    {"speaker.1", "FM3.4 9.6Q3.4 9 4 9L6.8 9L10.6 5.6Q11.6 4.8 11.6 6.2L11.6 17.8Q11.6 19.2 10.6 18.4L6.8 15L4 15Q3.4 15 3.4 14.4Z;A11.4 12 4 -40 40"},
    {"speaker.2", "FM3.4 9.6Q3.4 9 4 9L6.8 9L10.6 5.6Q11.6 4.8 11.6 6.2L11.6 17.8Q11.6 19.2 10.6 18.4L6.8 15L4 15Q3.4 15 3.4 14.4Z;A11.4 12 4 -40 40;A11.4 12 7.2 -42 42"},
    {"speaker.3", "FM3.4 9.6Q3.4 9 4 9L6.8 9L10.6 5.6Q11.6 4.8 11.6 6.2L11.6 17.8Q11.6 19.2 10.6 18.4L6.8 15L4 15Q3.4 15 3.4 14.4Z;A11.4 12 4 -40 40;A11.4 12 7.2 -42 42;A11.4 12 10.3 -43 43"},
    {"network", "R9 3.4 6 5.2 1.4;R3 15.4 6 5.2 1.4;R15 15.4 6 5.2 1.4;M12 8.8L12 12;M6 15.2L6 12L18 12L18 15.2"},
    {"wifi", "FO12 18.2 1.7;A12 18.4 5.4 -135 -45;A12 18.4 9.8 -135 -45;A12 18.4 14.2 -135 -45"}, {"wifi.2", "FO12 18.2 1.7;A12 18.4 5.4 -135 -45;A12 18.4 9.8 -135 -45"}, {"wifi.1", "FO12 18.2 1.7;A12 18.4 5.4 -135 -45"},
    {"wifi.off", "FO12 18.2 1.7;A12 18.4 5.4 -135 -45;A12 18.4 9.8 -135 -45;A12 18.4 14.2 -135 -45;EM2.4 4.6L4.6 2.4L21.6 19.4L19.4 21.6Z;M4 4L20 20"},
    {"network.off", "R9 3.4 6 5.2 1.4;R3 15.4 6 5.2 1.4;R15 15.4 6 5.2 1.4;M12 8.8L12 12;M6 15.2L6 12L18 12L18 15.2;EM2.4 4.6L4.6 2.4L21.6 19.4L19.4 21.6Z;M4 4L20 20"},
    {"wifi", "A12 18 12.6 -132 -48;A12 18 8.4 -132 -48;A12 18 4.4 -130 -50;FO12 17.6 1.5"},
    {"package", "M12 3.4L19.8 7.4L19.8 16.6L12 20.6L4.2 16.6L4.2 7.4Z;M4.6 7.6L12 11.4L19.4 7.6;M12 11.4L12 20.2;M8.2 5.4L15.8 9.4"}, {"widgets", "R3.6 3.6 7.4 7.4 2;R13 3.6 7.4 7.4 2;R3.6 13 7.4 7.4 2;R13 13 7.4 7.4 2;M16.7 5.6L16.7 9;M15 7.3L18.4 7.3"}, {"hammer", "M13.6 10.4L5.4 18.6Q4.6 20 6 20.4Q7 20.4 7.6 19.8L15 12;M10.2 6.2L14 4.2Q16 3.8 17.4 5.2L20.6 8.6L17 12.2L13.6 8.8Z"}, {"bug", "R7.6 8.4 8.8 11.4 4.4;M9 8.4Q9 5 12 5Q15 5 15 8.4;M12 11L12 19.4;M7.4 12L3.8 10.4;M16.6 12L20.2 10.4;M7.4 15.6L3.8 17.4;M16.6 15.6L20.2 17.4"}, {"stop", "FR6 6 12 12 2.4"},
    {"plug", "M9 3.4L9 7.8;M15 3.4L15 7.8;M6.4 8L17.6 8L17.6 10.8Q17.6 16 12 16Q6.4 16 6.4 10.8Z;M12 16L12 20.6"},
    {"battery", "R2 7.2 17.6 9.6 2.8;FM21 10.2Q22.6 10.6 22.6 12Q22.6 13.4 21 13.8Z;FR4.2 9.4 13.2 5.2 1.2"},
    {"moon", "M20 14.4C18.9 14.9 17.7 15.1 16.4 15.1C12 15.1 8.8 11.9 8.8 7.5C8.8 6.2 9.1 5 9.6 3.9C6 5.1 3.7 8.3 3.7 12C3.7 16.8 7.4 20.3 12 20.3C15.7 20.3 18.8 18 20 14.4Z"},
    {"sun", "O12 12 3.9;M12 3.2L12 4.9;M12 19.1L12 20.8;M3.2 12L4.9 12;M19.1 12L20.8 12;M5.8 5.8L7 7;M17 17L18.2 18.2;M5.8 18.2L7 17;M17 7L18.2 5.8"},
    {"night", "O12 12 4;A12 12 8.4 100 260;M12 3.6L12 20.4"},
    {"bell", "M5.4 17.2Q6.8 15.6 6.8 13L6.8 10.4Q6.8 5 12 5Q17.2 5 17.2 10.4L17.2 13Q17.2 15.6 18.6 17.2Z;M10 20Q12 21.4 14 20;M12 5L12 3.4"},
    {"controls", "R3.4 4 17.2 7 3.5;FO7.3 7.5 2;R3.4 13 17.2 7 3.5;FO16.7 16.5 2"},
    {"keyboard", "R2.2 5.8 19.6 12.4 2.4;M6 9.6L6.2 9.6;M9.9 9.6L10.1 9.6;M13.9 9.6L14.1 9.6;M17.8 9.6L18 9.6;M8 14.4L16 14.4"},
    {"pencil", "M4.4 19.6L5.4 15.4L15.8 5Q17 3.8 18.2 5L19 5.8Q20.2 7 19 8.2L8.6 18.6Z;M13.8 7L17 10.2"},
    {"brush", "M19.6 4.4L11.2 12.8;M10.8 12.2Q7.4 11.8 6.6 15Q6.2 17.6 4.2 19.2Q9.6 20.6 11.4 17.4Q12.6 15 10.8 12.2Z"},
    {"line", "M5 19L19 5"}, {"rect", "R4 6 16 12 1.4"}, {"oval", "O12 12 7.6"}, {"eraser", "M8.6 19.4L4.6 15.4Q3.6 14.4 4.6 13.4L13.4 4.6Q14.4 3.6 15.4 4.6L19.4 8.6Q20.4 9.6 19.4 10.6L10.6 19.4Z;M9 9L15 15;M9 19.4L20 19.4"},
    {"bucket", "M11 4.4L19 12.4L11.6 19.8Q10.8 20.6 10 19.8L4 13.8Q3.2 13 4 12.2Z;M4.4 13L18.4 13;FM20.6 15.4Q22.4 18 22.2 19.2Q21.8 20.6 20.6 20.6Q19.4 20.6 19 19.2Q18.8 18 20.6 15.4Z"},
    {"reload", "A12 12.6 7.4 -40 262;M18.4 3.6L18.2 8L13.8 7.8"}, {"power", "A12 12.8 7.6 -52 232;M12 3.6L12 11.6"},
    {"play", "FM8 5.4Q8 4.2 9 4.8L18.6 11.1Q19.6 12 18.6 12.9L9 19.2Q8 19.8 8 18.6Z"}, {"pause", "FR6.8 5 3.8 14 1;FR13.4 5 3.8 14 1"},
    {"select", "M4 8L4 6Q4 4 6 4L8 4;M11 4L13 4;M16 4L18 4Q20 4 20 6L20 8;M20 11L20 13;M20 16L20 18Q20 20 18 20L16 20;M13 20L11 20;M8 20L6 20Q4 20 4 18L4 16;M4 13L4 11"}, {"text", "M5.6 7.6L5.6 5.2L18.4 5.2L18.4 7.6;M12 5.4L12 19;M9.4 19L14.6 19"},
    {"picker", "M12.6 7.4L16.6 11.4;M14 8.8L6.6 16.2Q5.4 17.4 5 19Q6.6 18.6 7.8 17.4L15.2 10;M14 6L16 4Q17.6 2.6 19.4 4.6Q21.4 6.4 20 8L18 10Z"},
    {"previous", "FM19 5.4Q19 4.4 18 5L8.6 11.2Q7.6 12 8.6 12.8L18 19Q19 19.6 19 18.6Z;M5.6 5.6L5.6 18.4"}, {"next", "FM5 5.4Q5 4.4 6 5L15.4 11.2Q16.4 12 15.4 12.8L6 19Q5 19.6 5 18.6Z;M18.4 5.6L18.4 18.4"},
    {"repeat", "M5 11L5 9.6Q5 7 7.6 7L18.4 7;M15.6 4L18.6 7L15.6 10;M19 13L19 14.4Q19 17 16.4 17L5.6 17;M8.4 20L5.4 17L8.4 14"},
    {"divide", "M5 12L19 12;FO12 6.6 1.6;FO12 17.4 1.6"}, {"equal", "M5.4 9L18.6 9;M5.4 15L18.6 15"}, {"root", "M3.4 13.4L6.2 12L9.8 19.4L14.4 4.8L20.8 4.8"},
    {"backspace", "M8.6 5.6L3 12L8.6 18.4L19 18.4Q20.8 18.4 20.8 16.6L20.8 7.4Q20.8 5.6 19 5.6Z;M11.4 9.4L16.6 14.6;M16.6 9.4L11.4 14.6"},
    {"star", "F*12 12 10"}, {"globe", "O12 12 8.6;M3.6 12L20.4 12;M12 3.4C7 8 7 16 12 20.6;M12 3.4C17 8 17 16 12 20.6"},
    {"lock", "R5.4 10.6 13.2 9.6 2.2;M8.2 10.4L8.2 7.8Q8.2 4 12 4Q15.8 4 15.8 7.8L15.8 10.4"},
    {"cpu", "R6 6 12 12 2.2;R9.6 9.6 4.8 4.8 .8;M9.4 3.2L9.4 5.6;M14.6 3.2L14.6 5.6;M9.4 18.4L9.4 20.8;M14.6 18.4L14.6 20.8;M3.2 9.4L5.6 9.4;M3.2 14.6L5.6 14.6;M18.4 9.4L20.8 9.4;M18.4 14.6L20.8 14.6"},
    {"memory", "R2.6 7 18.8 8.6 1.8;M6.6 10L6.6 12.4;M10.2 10L10.2 12.4;M13.8 10L13.8 12.4;M17.4 10L17.4 12.4;M5.4 16L5.4 18;M9.8 16L9.8 18;M14.2 16L14.2 18;M18.6 16L18.6 18"},
    {"gauge", "A12 13.6 8.6 -205 25;M12 13.6L15.6 9.2;FO12 13.6 1.5"}, {"pulse", "M2.8 12.6L7 12.6L9.4 6L13.8 18.4L16.2 12.6L21.2 12.6"},
    {"terminal", "R3 4.4 18 15.2 2.8;M7 9L10.4 12L7 15;M12.4 15.4L16.8 15.4"}, {"copy", "R8.6 8.6 11.6 12 2.2;M15.4 8.4L15.4 5.6Q15.4 3.4 13.2 3.4L6 3.4Q3.8 3.4 3.8 5.6L3.8 13.2Q3.8 15.4 6 15.4L8.4 15.4"},
    {"sort", "M7 5L7 19;M3.6 15.6L7 19L10.4 15.6;M17 19L17 5;M13.6 8.4L17 5L20.4 8.4"}, {"book", "M12 6.6Q9 4.4 3.8 5L3.8 18Q9 17.4 12 19.6Q15 17.4 20.2 18L20.2 5Q15 4.4 12 6.6Z;M12 6.6L12 19.4"},
    {"widgets", "R3.6 3.6 7.4 7.4 2.2;R13 3.6 7.4 7.4 2.2;R3.6 13 16.8 7.4 2.2"}, {"music", "FO7.2 17.4 2.7;FO17.2 15.2 2.7;M9.8 17.2L9.8 6.4L19.8 4.2L19.8 15"},
    {"person", "O12 8.2 3.8;M4.6 19.8Q5.2 14.4 12 14.4Q18.8 14.4 19.4 19.8Z"}, {"window", "R3.2 4.6 17.6 14.8 2.6;M3.4 8.8L20.6 8.8"},
    {"undo", "M8.6 4.4L4.2 8.8L8.6 13.2;M4.6 8.8L14.4 8.8Q19.6 8.8 19.6 14Q19.6 19.2 14.4 19.2L10 19.2"}, {"redo", "M15.4 4.4L19.8 8.8L15.4 13.2;M19.4 8.8L9.6 8.8Q4.4 8.8 4.4 14Q4.4 19.2 9.6 19.2L14 19.2"},
    {"textsize", "M2.8 18.6L8.2 5.4L13.6 18.6;M4.8 14L11.6 14;M14.8 18.6L18 10.6L21.2 18.6;M15.9 16L20.1 16"}, {"save", "M4 6Q4 4 6 4L15.6 4L20 8.4L20 18Q20 20 18 20L6 20Q4 20 4 18Z;M8 4L8 8.6L14.6 8.6L14.6 4;R7.6 13 8.8 6.8 .8"},
    {"usb", "R7 9.6 10 11 2.2;M8.8 9.6L8.8 3.8L15.2 3.8L15.2 9.6;M11 6.6L11 6.9;M13 6.6L13 6.9;FO12 17.4 1"},
    {"eject", "M12 5.4L18.8 13L5.2 13Z;M5.2 17.8L18.8 17.8"}, {"drop", "M12 3.8C12 3.8 5.8 10.6 5.8 14.6C5.8 18 8.6 20.4 12 20.4C15.4 20.4 18.2 18 18.2 14.6C18.2 10.6 12 3.8 12 3.8Z"},
};
int sym_index(const char *n) { for (int i = 0; i < (int)ARRAY_LEN(syms); i++) if (!strcmp(syms[i].name, n)) return i; return -1; }

void logo_star(float cx, float cy, float r) { /* four concave sides */
    float k = r * .16f;
    path_move(cx, cy - r);
    path_quad(cx + k, cy - k, cx + r, cy); path_quad(cx + k, cy + k, cx, cy + r);
    path_quad(cx - k, cy + k, cx - r, cy); path_quad(cx - k, cy - k, cx, cy - r);
    path_close();
}
static void gear(float cx, float cy, float ro, float ri, int n) {
    for (int i = 0; i < n * 4; i++) { /* flat teeth with sloped sides */
        static const float at[4] = {-.36f, -.17f, .17f, .36f};
        double a = PI * 2 * ((double)(i / 4) + (double)at[i & 3]) / n;
        float r = (i & 3) == 1 || (i & 3) == 2 ? ro : ri, x = cx + (float)cos(a) * r, y = cy + (float)sin(a) * r;
        if (i) path_line(x, y); else path_move(x, y);
    }
    path_close();
}
static float num(const char **s) {
    char *e;
    while (**s == ' ') ++*s;
    float v = (float)strtod(*s, &e);
    *s = e;
    return v;
}
static void sym_path(const char **s) {
    for (; **s && **s != ';';) {
        float v[6] = {0};
        char op = *(*s)++;
        int n = op == 'M' || op == 'L' ? 2 : op == 'Q' ? 4 : op == 'C' ? 6 : op == 'O' || op == '*' ? 3 : op == 'A' || op == 'R' || op == 'G' ? 5 : 0;
        for (int i = 0; i < n; i++) v[i] = num(s);
        if (op == 'M') path_move(v[0], v[1]);
        else if (op == 'L') path_line(v[0], v[1]);
        else if (op == 'Q') path_quad(v[0], v[1], v[2], v[3]);
        else if (op == 'C') path_cubic(v[0], v[1], v[2], v[3], v[4], v[5]);
        else if (op == 'Z') path_close();
        else if (op == 'O') path_ellipse(v[0], v[1], v[2], v[2], false);
        else if (op == 'A') path_arc(v[0], v[1], v[2], v[3] * (float)PI / 180, v[4] * (float)PI / 180);
        else if (op == 'R') path_rrect(v[0], v[1], v[2], v[3], v[4]);
        else if (op == 'G') gear(v[0], v[1], v[2], v[3], (int)v[4]);
        else if (op == '*') logo_star(v[0], v[1], v[2]);
    }
}
/* Coverage of a symbol in a box of size + 2 pixels; used by the glyph cache. */
u8 *sym_mask(int idx, float size, struct rect *box) {
    int w = (int)ceil(size) + 2;
    struct rect b = {-1, -1, w, w};
    u8 *m = calloc((size_t)(w * w), 1), *t = malloc((size_t)(w * w));
    if (!m || !t) { free(m); free(t); return NULL; }
    float k = size / 24, line = MAX(1.15f, 1.75f * k);
    for (const char *s = syms[idx].d; *s; s += *s == ';') {
        bool fill = *s == 'F', cut = *s == 'E';
        s += fill || cut;
        path_new(0, 0, k, k);
        sym_path(&s);
        if (fill || cut) path_mask(t, b); else path_stroke_mask(t, b, line);
        for (int i = 0; i < w * w; i++) m[i] = cut ? (u8)(m[i] * (255 - t[i]) / 255) : MAX(m[i], t[i]);
    }
    free(t);
    *box = b;
    return m;
}

/* ---- colour icons ---- */
static struct canvas *C;
static float X, Y, S;
static void np(void) { path_new(X, Y, S, S); }
static struct paint map(struct paint p) { p.x0 = X + p.x0 * S; p.y0 = Y + p.y0 * S; if (p.kind == 2) p.x1 *= S; else { p.x1 = X + p.x1 * S; p.y1 = Y + p.y1 * S; } return p; }
static void fill(struct paint p) { p = map(p); g_path(C, &p); }
static void line(float w, struct paint p) { p = map(p); g_stroke(C, w * S, &p); }
static struct paint down(u32 a, u32 b, float y0, float y1) { return linear(a, b, 0, y0, 0, y1); }
static void rr(float x, float y, float w, float h, float r, struct paint p) { np(); path_rrect(x, y, w, h, r); fill(p); }
static void dot(float x, float y, float r, struct paint p) { np(); path_ellipse(x, y, r, r, false); fill(p); }
static void seg(float a, float b, float c, float d, float w, u32 col) { np(); path_move(a, b); path_line(c, d); line(w, solid(col)); }
static void sym(const char *name, float cx, float cy, float size, u32 col) { sym_draw(C, name, X + cx * S, Y + cy * S, size * S, col); }
#define W_ 0xFFFFFFFFu

/* Soft shadow below a shape: the shape itself, blurred and moved down a little. */
static void cast(void (*shape)(void), float dy, int blur, int alpha) {
    struct canvas *c = C, t = canvas_new(c->w, c->h);
    if (!t.px) return;
    float y = Y;
    C = &t; Y += dy * S;
    shape();
    struct paint black = solid(0xFF000000);
    g_path(&t, &black);
    g_blur(&t, R(0, 0, t.w, t.h), MAX(1, (int)((float)blur * S + .5f)));
    C = c; Y = y;
    g_over(c, 0, 0, &t, R(0, 0, t.w, t.h), alpha);
    canvas_free(&t);
}
static void tile_shape(void) { np(); path_rrect(7, 6, 86, 86, 19.5f); }
static void tile(u32 top, u32 bottom) {
    cast(tile_shape, 2.2f, 2, 74);
    tile_shape(); fill(down(top, bottom, 6, 92));
    np(); path_rrect(7.7f, 6.7f, 84.6f, 84.6f, 18.9f);            /* rim light, strongest at the top */
    struct paint p = linear3(luma(top) > 200 ? 0xF0FFFFFF : 0x8CFFFFFF, 0x10FFFFFF, luma(top) > 200 ? 0x18000000 : 0x38FFFFFF, 0, 6, 0, 92);
    line(1.4f, p);
}
static void i_files(void) {
    tile(0xFF58BDFF, 0xFF0A6BF2);
    np(); path_move(22, 38); path_quad(22, 31, 28, 31); path_line(42, 31); path_quad(45, 31, 47, 33.4f); path_line(50, 37); path_line(72, 37); path_quad(78, 37, 78, 43); path_line(78, 52); path_line(22, 52); path_close();
    fill(down(0xFFBFE2FF, 0xFF8CC8FF, 31, 50));
    rr(20, 42, 60, 31, 6.5f, down(0xFFFFFFFF, 0xFFDDEEFF, 42, 73));
    np(); logo_star(50, 57.5f, 11); fill(down(0xFF3E9BFF, 0xFF0A62E0, 47, 68));
}
static void i_apps(void) {
    static const u32 c[9] = {0xFF2F8BFF, 0xFF18B9D0, 0xFF31C46C, 0xFFFFBE2B, 0xFFFF8B3A, 0xFFFF5B5E, 0xFFFF62A6, 0xFF8D6CFF, 0xFF98A2B3};
    tile(0xFFFFFFFF, 0xFFE6E9F0);
    for (int j = 0; j < 3; j++) for (int i = 0; i < 3; i++) { u32 k = c[j * 3 + i]; float y = 23.5f + (float)j * 18.6f; rr(24.5f + (float)i * 18.6f, y, 13.8f, 13.8f, 4.4f, down(mix(k, W_, 52), k, y, y + 13)); }
}
static void i_terminal(void) {
    tile(0xFF43464F, 0xFF15161A);
    np(); path_move(27, 35); path_line(41, 48.5f); path_line(27, 62); line(6.2f, solid(W_));
    seg(48, 63, 66, 63, 6.2f, 0xFFA9B2C3);
}
static void i_editor(void) {
    tile(0xFFFFFFFF, 0xFFEBEDF2);
    for (int i = 0; i < 5; i++) rr(22, 25 + (float)i * 10.5f, i == 4 ? 22 : i & 1 ? 50 : 56, 3.6f, 1.8f, solid(0xFFC3C9D4));
    np(); path_move(47, 76); path_line(50, 65); path_line(74, 41); path_line(82, 49); path_line(58, 73); path_close(); fill(linear(0xFFFFB52E, 0xFFFF8A1F, 56, 52, 70, 66));
    np(); path_move(47, 76); path_line(50, 65); path_line(58, 73); path_close(); fill(solid(0xFFFFE3B8));
    np(); path_move(47, 76); path_line(48.3f, 71); path_line(52, 74.7f); path_close(); fill(solid(0xFF3B3E47));
    np(); path_move(74, 41); path_line(77, 38); path_quad(79, 36, 81, 38); path_line(85, 42); path_quad(87, 44, 85, 46); path_line(82, 49); path_close(); fill(solid(0xFFFF6F61));
}
static void i_player(void) {
    static const float h[7] = {13, 27, 44, 30, 52, 24, 11};
    tile(0xFFFF6A8D, 0xFF8A2BE2);
    for (int i = 0; i < 7; i++) rr(20.6f + (float)i * 8.7f, 49 - h[i] / 2, 5.6f, h[i], 2.8f, down(0xFFFFFFFF, 0xFFF3DDFF, 49 - h[i] / 2, 49 + h[i] / 2));
}
static void i_browser(void) {
    tile(0xFFFFFFFF, 0xFFE9EDF4);
    dot(50, 49, 32, down(0xFF52C3FF, 0xFF0B57E3, 17, 81));
    np(); path_ellipse(50, 49, 14.5f, 31, false); line(2.6f, solid(0xE6FFFFFF));
    seg(18.5f, 49, 81.5f, 49, 2.6f, 0xE6FFFFFF);
    np(); path_move(24, 31.5f); path_quad(50, 41, 76, 31.5f); line(2.6f, solid(0xE6FFFFFF));
    np(); path_move(24, 66.5f); path_quad(50, 57, 76, 66.5f); line(2.6f, solid(0xE6FFFFFF));
}
static void i_settings(void) {
    tile(0xFFA9AFBB, 0xFF5D636F);
    np(); gear(50, 49, 33, 27, 12); path_ellipse(50, 49, 21, 21, true); fill(down(0xFFFFFFFF, 0xFFD4D8E0, 16, 82));
    for (int i = 0; i < 3; i++) { double a = PI * 2 * i / 3 - PI / 2; seg(50, 49, 50 + (float)cos(a) * 23, 49 + (float)sin(a) * 23, 5.5f, 0xFFECEEF2); }
    dot(50, 49, 9, solid(0xFFF4F5F8)); dot(50, 49, 4.2f, solid(0xFF747A87));
}
static void i_calculator(void) {
    tile(0xFF5B5F69, 0xFF22242A);
    rr(21, 19, 58, 16, 5, solid(0x38FFFFFF)); rr(62, 24, 11, 6, 2, solid(0xF0FFFFFF)); rr(52, 24, 6, 6, 2, solid(0xF0FFFFFF));
    for (int j = 0; j < 3; j++) for (int i = 0; i < 4; i++) rr(21 + (float)i * 15.3f, 41 + (float)j * 14.3f, 12.1f, 10.8f, 4, solid(i == 3 ? 0xFF3B9BFF : j ? 0xFFDFE3EA : 0xFF9BA3B1));
}
static void i_monitor(void) {
    tile(0xFF27405A, 0xFF0B1420);
    for (int i = 0; i < 4; i++) seg(16, 27 + (float)i * 15, 84, 27 + (float)i * 15, .9f, 0x26FFFFFF);
    static const float v[] = {16, 55, 29, 55, 36, 34, 47, 71, 55, 45, 60, 55, 84, 55};
    np(); path_move(v[0], v[1]); for (int i = 2; i < 14; i += 2) path_line(v[i], v[i + 1]); line(4.6f, linear(0xFF38D6E8, 0xFF5BF08F, 16, 0, 84, 0));
}
static void i_paint(void) {
    tile(0xFFFFFFFF, 0xFFE9ECF3);
    np(); path_move(22, 68); path_cubic(28, 40, 42, 40, 44, 56); path_cubic(46, 72, 62, 70, 70, 50); line(10.5f, linear3(0xFFFF4F8B, 0xFFFF9A3D, 0xFFFFCB2E, 20, 60, 72, 50));
    np(); path_move(66, 47); path_line(82, 20); path_quad(85, 16, 88, 19); path_quad(90, 21, 87, 25); path_line(72, 52); path_close(); fill(linear(0xFF4A5164, 0xFF262A36, 68, 30, 84, 40));
    np(); path_move(66, 46.4f); path_line(73.4f, 51.6f); path_quad(71, 61, 61, 62); path_quad(64, 55, 66, 46.4f); path_close(); fill(solid(0xFFFFB52E));
}
static void i_snake(void) {
    tile(0xFF86E57B, 0xFF1F9D55);
    np(); path_move(23, 68); path_line(43, 68); path_quad(47, 68, 47, 64); path_line(47, 49); path_quad(47, 45, 51, 45); path_line(66, 45); path_quad(70, 45, 70, 41); path_line(70, 30); line(11.5f, down(0xFFFFFFFF, 0xFFE3F7E6, 30, 68));
    dot(67.6f, 29, 1.7f, solid(0xFF1B5E37)); dot(72.6f, 29, 1.7f, solid(0xFF1B5E37));
    dot(30, 36, 7, down(0xFFFF7A6E, 0xFFE8352E, 29, 43)); seg(30, 29, 33, 25, 2, 0xFF1B5E37);
}
static void i_about(void) {
    tile(0xFF4B8DFF, 0xFF172A8C);
    np(); path_ellipse(50, 49, 27, 27, false); fill(radial(0x66BFE0FF, 0x00BFE0FF, 50, 49, 27));
    np(); logo_star(50, 49, 31); fill(down(0xFFFFFFFF, 0xFFC4DBFF, 18, 80));
}
static void i_xevyron(void) { np(); logo_star(50, 50, 46); fill(down(0xFF7DB9FF, 0xFF2D5BFF, 4, 96)); }

static void folder_back(void) { np(); path_move(7, 28); path_quad(7, 19, 16, 19); path_line(35, 19); path_quad(40, 19, 43, 22.5f); path_line(47, 27); path_line(84, 27); path_quad(93, 27, 93, 36); path_line(93, 74); path_quad(93, 83, 84, 83); path_line(16, 83); path_quad(7, 83, 7, 74); path_close(); }
static void folder(const char *emblem) {
    cast(folder_back, 1.6f, 2, 60);
    folder_back(); fill(down(0xFF4FB0F5, 0xFF2C8FE0, 19, 60));
    rr(7, 33.5f, 86, 49.5f, 8, down(0xFF8FD4FF, 0xFF4DAEF7, 33, 83));
    np(); path_move(12, 34.3f); path_line(88, 34.3f); line(1.3f, solid(0x9CFFFFFF));
    if (emblem) sym(emblem, 50, 59, 34, 0xB01F78CF);
}
static void page_shape(void) { np(); path_move(24, 7); path_line(60, 7); path_line(80, 27); path_line(80, 87); path_quad(80, 93, 74, 93); path_line(26, 93); path_quad(20, 93, 20, 87); path_line(20, 13); path_quad(20, 7, 26, 7); path_close(); }
static void page(const char *label, u32 col) {
    cast(page_shape, 1.8f, 2, 66);
    page_shape(); fill(down(0xFFFFFFFF, 0xFFF1F3F7, 7, 93));
    page_shape(); line(.9f, solid(0x22000000));
    np(); path_move(60, 7); path_line(80, 27); path_line(66, 27); path_quad(60, 27, 60, 21); path_close(); fill(linear(0xFFD5DAE3, 0xFFF2F4F8, 62, 25, 72, 15));
    if (label) {
        int f = FT(BOLD, MAX(40, (int)(145 * S))), w = text_w(f, label);
        if (S > .3f) g_text(C, f, (int)(X + 50 * S) - w / 2, (int)(Y + 74 * S), label, col);
    }
}
static void lines(int n, float y) { for (int i = 0; i < n; i++) rr(30, y + (float)i * 9.4f, i == n - 1 ? 22 : 40, 3, 1.5f, solid(0xFFC4CAD5)); }
static void i_file(void) { page(NULL, 0); }
static void i_text(void) { page(NULL, 0); lines(6, 34); }
static void i_code(void) { page("CODE", 0xFF7A8296); np(); path_move(41, 40); path_line(31, 50); path_line(41, 60); path_move(59, 40); path_line(69, 50); path_line(59, 60); line(4.4f, solid(0xFF3B9BFF)); }
static void i_web(void) { page("HTML", 0xFF7A8296); sym("globe", 50, 50, 38, 0xFF2F8BFF); }
static void i_config(void) { page("CONF", 0xFF7A8296); sym("gear", 50, 50, 38, 0xFF8A93A5); }
static void i_picture(void) { page("IMAGE", 0xFF7A8296); rr(29, 34, 42, 31, 4, down(0xFF7CC9FF, 0xFFBFE6FF, 34, 60)); np(); path_move(29, 61); path_line(42, 47); path_line(52, 57); path_line(59, 51); path_line(71, 62); path_quad(71, 65, 67, 65); path_line(33, 65); path_quad(29, 65, 29, 61); path_close(); fill(solid(0xFF2FA36B)); dot(61, 42, 3.6f, solid(0xFFFFD34D)); }
static void i_program(void) { tile(0xFFE9ECF2, 0xFFBEC5D1); rr(19, 22, 62, 54, 7, down(0xFF343843, 0xFF1C1E25, 22, 76)); rr(19, 22, 62, 11, 5, solid(0xFF4B505D)); np(); path_move(28, 44); path_line(36, 51); path_line(28, 58); line(4, solid(W_)); seg(41, 60, 53, 60, 4, 0xFFA9B2C3); }
static void i_drive(void) {
    np(); path_rrect(9, 26, 82, 50, 9); fill(down(0xFFD9DDE4, 0xFF9AA2AF, 26, 76));
    rr(9, 26, 82, 36, 9, down(0xFFF6F8FB, 0xFFCDD3DC, 26, 62)); np(); path_rrect(9.6f, 26.6f, 80.8f, 48.8f, 8.6f); line(1.2f, solid(0x55FFFFFF));
    dot(80, 69, 2.2f, solid(0xFF3BD17A)); np(); logo_star(50, 44, 11); fill(solid(0xFF7F8898));
}
static void i_drive_usb(void) { /* a stick */
    np(); path_rrect(35, 7, 30, 30, 3); fill(down(0xFFF4F6FA, 0xFFAEB6C3, 7, 37)); np(); path_rrect(35.6f, 7.6f, 28.8f, 28.8f, 2.6f); line(1.2f, solid(0x60707A8A));
    rr(41, 15, 6, 8, 1, solid(0xFF4A5160)); rr(53, 15, 6, 8, 1, solid(0xFF4A5160));
    rr(26, 32, 48, 61, 11, down(0xFF5AA9FF, 0xFF1F63D6, 32, 93)); np(); path_rrect(26.6f, 32.6f, 46.8f, 59.8f, 10.6f); line(1.2f, solid(0x55FFFFFF));
    np(); logo_star(50, 62, 11); fill(solid(0xF0FFFFFF)); dot(50, 84, 2.2f, solid(0xFF8CF5B4));
}
static void i_studio(void) { /* brackets around a hammer */
    tile(0xFF5C6BF7, 0xFF2B2F8F);
    struct paint w = solid(W_);
    np(); path_move(33, 30); path_line(17, 50); path_line(33, 70); line(6, w);
    np(); path_move(67, 30); path_line(83, 50); path_line(67, 70); line(6, w);
    np(); path_move(56, 25); path_line(44, 75); line(6, solid(0xFFFFC857));
}
static void i_installer(void) { /* an arrow into a drive */
    tile(0xFF4FD8C4, 0xFF0B7F93);
    rr(19, 55, 62, 22, 6.5f, down(0xFFFFFFFF, 0xFFD3ECEF, 55, 77));
    dot(70, 66, 3, solid(0xFF14A08F)); rr(28, 64.4f, 26, 3.2f, 1.6f, solid(0x66107A8A));
    np(); path_move(45.4f, 19); path_line(54.6f, 19); path_line(54.6f, 32); path_line(65, 32); path_line(50, 48.5f); path_line(35, 32); path_line(45.4f, 32); path_close(); fill(down(0xFFFFFFFF, 0xFFE1F6F5, 19, 48));
}
static void warn_shape(void) { np(); path_move(41.5f, 15); path_quad(50, 1, 58.5f, 15); path_line(93, 74); path_quad(100, 89, 84, 90); path_line(16, 90); path_quad(0, 89, 7, 74); path_close(); }
static void i_warning(void) {
    cast(warn_shape, 2, 2, 70);
    warn_shape(); fill(down(0xFFFF7468, 0xFFDC2B22, 8, 90));
    warn_shape(); line(1.4f, down(0x90FFFFFF, 0x20FFFFFF, 8, 90));
    rr(45.4f, 32, 9.2f, 30, 4.6f, solid(W_)); dot(50, 74, 5.6f, solid(W_));
}
static void bin_shape(void) { np(); path_move(21, 20); path_line(79, 20); path_line(72.5f, 84); path_quad(72, 91, 65, 91); path_line(35, 91); path_quad(28, 91, 27.5f, 84); path_close(); }
static void bin(bool full) {
    cast(bin_shape, 1.6f, 2, 60);
    if (full) { /* crumpled paper looking over the rim */
        static const float b[] = {36, 18, 11, 53, 13, 12, 66, 19, 9.5f};
        for (int i = 0; i < 9; i += 3) { dot(b[i], b[i + 1], b[i + 2], down(0xFFFFFFFF, 0xFFD3D9E2, b[i + 1] - 11, b[i + 1] + 11)); seg(b[i] - 5, b[i + 1] - 2, b[i] + 1, b[i + 1] + 3, 1.2f, 0x40586070); seg(b[i] + 2, b[i + 1] - 6, b[i] + 5, b[i + 1] + 1, 1.2f, 0x40586070); }
    }
    bin_shape(); fill(linear3(0xE6F2F5F9, 0xD0C3CBD6, 0xE6EDF1F6, 21, 0, 79, 0));
    for (int i = 0; i < 5; i++) { float t = (float)i / 4; seg(32 + t * 36, 30, 36 + t * 28, 82, 2.2f, 0x4D6B7687); }
    np(); path_ellipse(50, 20, 30, 5.6f, false); fill(down(0xFFFDFEFF, 0xFFC7CED9, 15, 26));
    np(); path_ellipse(50, 20, 25.5f, 3.7f, false); fill(solid(full ? 0xFFE3E8EF : 0xFF8E98A8));
}
static void i_trash(void) { bin(false); }
static void i_trash_full(void) { bin(true); }
static void i_computer(void) {
    np(); path_move(41, 70); path_line(59, 70); path_line(62, 85); path_line(38, 85); path_close(); fill(down(0xFFB9C0CB, 0xFF8C95A3, 70, 85)); rr(31, 84, 38, 4.4f, 2, solid(0xFFC9CFD8));
    rr(6, 13, 88, 59, 7, down(0xFF3B3F4A, 0xFF1D1F25, 13, 72)); rr(9.5f, 16.5f, 81, 52, 4, linear3(0xFF0B2C7A, 0xFF2B7BE8, 0xFF9AD8FF, 10, 68, 88, 16));
    np(); logo_star(50, 42.5f, 15); fill(solid(W_));
}

static const struct { const char *n; void (*f)(void); } icons[] = {
    {"files", i_files}, {"apps", i_apps}, {"terminal", i_terminal}, {"editor", i_editor}, {"studio", i_studio}, {"browser", i_browser}, {"settings", i_settings}, {"calculator", i_calculator}, {"monitor", i_monitor},
    {"paint", i_paint}, {"snake", i_snake}, {"player", i_player}, {"about", i_about}, {"xevyron", i_xevyron}, {"file", i_file}, {"text", i_text}, {"code", i_code}, {"web", i_web}, {"config", i_config}, {"picture", i_picture},
    {"program", i_program}, {"drive", i_drive}, {"drive.usb", i_drive_usb}, {"trash", i_trash}, {"trash.full", i_trash_full}, {"computer", i_computer},
    {"installer", i_installer}, {"warning", i_warning},
};
bool (*icon_picture)(const char *path, struct canvas *c) = bmp_load; /* programs that link the library of pictures put picture_load here */
static void render(const char *name) {
    if (!strncmp(name, "folder", 6)) { folder(name[6] == '.' ? name + 7 : NULL); return; }
    if (!strncmp(name, "app:", 4)) { /* an installed application: its picture, or the tile named in its app.conf */
        const struct appinfo *a = app_find(name);
        const char *v = a ? a->look : "";
        char p[PATH_MAX];
        struct canvas pic;
        if (*v && strncmp(v, "tile:", 5)) {
            path_join(p, sizeof p, a->dir, v);
            if (icon_picture(p, &pic)) {
                struct canvas s = canvas_scaled(&pic, C->w, C->h);
                tile(W_, W_);
                for (int i = 0; i < C->w * C->h && s.px; i++) { u32 al = C->px[i] >> 24, c = s.px[i]; C->px[i] = al << 24 | ((c >> 16 & 255) * al / 255) << 16 | ((c >> 8 & 255) * al / 255) << 8 | (c & 255) * al / 255; }
                canvas_free(&s); canvas_free(&pic);
                return;
            }
        }
        render(!strncmp(v, "tile:", 5) ? v : "tile:apps:7C818C");
        return;
    }
    if (!strncmp(name, "tile:", 5)) { /* tile:symbol:rrggbb - white symbol on a coloured tile */
        char s[32];
        strlcpy(s, name + 5, sizeof s);
        char *c = strchr(s, ':');
        u32 col = c ? RGB((u32)strtol(c + 1, NULL, 16)) : 0xFF8E8E93;
        if (c) *c = 0;
        tile(mix(col, W_, 46), col);
        sym(s, 50, 49, 60, W_);
        return;
    }
    for (int i = 0; i < (int)ARRAY_LEN(icons); i++) if (!strcmp(icons[i].n, name)) { icons[i].f(); return; }
    i_program();
}
const struct canvas *icon_get(const char *name, int size) {
    static struct { char name[48]; int size; u32 gen; u64 used; struct canvas c; } tab[96];
    static u64 tick;
    int old = 0;
    u32 gen = strncmp(name, "app:", 4) ? 0 : apps_generation();
    for (int i = 0; i < (int)ARRAY_LEN(tab); i++) {
        if (tab[i].size == size && tab[i].gen == gen && !strcmp(tab[i].name, name)) { tab[i].used = ++tick; return &tab[i].c; }
        if (tab[i].used < tab[old].used) old = i;
    }
    canvas_free(&tab[old].c);
    strlcpy(tab[old].name, name, sizeof tab->name);
    tab[old].size = size;
    tab[old].gen = gen;
    tab[old].used = ++tick;
    tab[old].c = canvas_new(size, size);
    struct canvas *keep = C;
    float kx = X, ky = Y, ks = S;
    C = &tab[old].c; X = Y = 0; S = (float)size / 100;
    render(tab[old].name);
    C = keep; X = kx; Y = ky; S = ks;
    return &tab[old].c;
}
void icon_draw(struct canvas *c, const char *name, float x, float y, float size) {
    const struct canvas *i = icon_get(name, (int)(size + .5f));
    g_over(c, (int)floor(x + .5f), (int)floor(y + .5f), i, R(0, 0, i->w, i->h), 255);
}
