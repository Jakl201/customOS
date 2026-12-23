/* Generated wallpapers: overlapping silk-like sheets. Every sheet has an edge (a circle or a wave); behind the edge a
 * thin rim catches the light, then the colour runs through a ramp, and the sheet casts a soft shadow on those below.
 * Being computed, they fit every resolution, and each one has a light and a dark version. */
#include <gfx.h>

struct sheet {
    float a, b, c, d;           /* circle: centre, radius, squash; wave: height, swing, frequency, phase */
    bool wave;
    float width, sway;          /* length of the ramp and how much it varies along the edge */
    float rim, shade;
    u32 ramp[4];
};
struct paper { const char *id, *name; u32 sky[3]; int n; struct sheet s[7]; };
static const struct paper papers[] = {
    {"flow", "Xevyron Flow", {0xFF6FA6D6, 0xFFB9D3E8, 0xFF2D7FD0}, 7, {
        {1.52f, 1.28f, 1.42f, 1.00f, false, .62f, .30f, .85f, .20f, {0xFF9ED8F7, 0xFF3FA4EC, 0xFF1567CF, 0xFF0A3E9E}},
        {1.62f, 1.38f, 1.32f, 1.00f, false, .34f, .45f, .55f, .26f, {0xFF7FD6F2, 0xFF1E93E6, 0xFF0B55C4, 0xFF083A9A}},
        {1.66f, 1.52f, 1.26f, 1.06f, false, .55f, .35f, .80f, .30f, {0xFFB7ECFA, 0xFF35B3EE, 0xFF0F6BDA, 0xFF0A3BA6}},
        {.66f, .13f, 2.35f, .55f, true, .50f, .40f, .70f, .34f, {0xFFA6D9F8, 0xFF2E93EC, 0xFF0D50CB, 0xFF072C86}},
        {1.74f, 1.70f, 1.13f, 1.10f, false, .60f, .30f, .75f, .32f, {0xFF8FE3F7, 0xFF1E8FEA, 0xFF0B45BE, 0xFF06287C}},
        {.83f, .10f, 2.10f, 2.30f, true, .42f, .45f, .60f, .36f, {0xFF74C4F6, 0xFF1C74E2, 0xFF0A3DB4, 0xFF051F66}},
        {.99f, .09f, 2.60f, 4.10f, true, .30f, .30f, .45f, .34f, {0xFF58ABF2, 0xFF1359CC, 0xFF07308F, 0xFF041A56}}}},
    {"dusk", "Dusk", {0xFF5B5E9C, 0xFFE7B7A5, 0xFFE58B7B}, 5, {
        {.50f, .10f, 1.90f, .20f, true, .50f, .30f, .55f, .18f, {0xFFF6C3A6, 0xFFE28A86, 0xFFA95C8C, 0xFF6B3F80}},
        {.62f, .13f, 2.30f, 1.70f, true, .45f, .35f, .55f, .26f, {0xFFF0A08F, 0xFFC9628A, 0xFF843F86, 0xFF4B2A6C}},
        {.74f, .11f, 1.80f, 3.10f, true, .42f, .35f, .50f, .30f, {0xFFDB7F93, 0xFF9C4488, 0xFF5B2D76, 0xFF331C54}},
        {.86f, .10f, 2.50f, .40f, true, .36f, .30f, .42f, .32f, {0xFFA85A92, 0xFF6A3280, 0xFF3D2060, 0xFF231442}},
        {.98f, .07f, 2.20f, 2.20f, true, .25f, .30f, .35f, .32f, {0xFF6E3C80, 0xFF43235F, 0xFF281642, 0xFF170D2C}}}},
    {"mint", "Glacier", {0xFFC9E6E4, 0xFFEFF7F4, 0xFF9AD0CF}, 5, {
        {1.40f, 1.40f, 1.35f, 1.00f, false, .60f, .35f, .80f, .14f, {0xFFF2FBF8, 0xFFB5E2DC, 0xFF6DBFC0, 0xFF37929F}},
        {.60f, .12f, 2.10f, 1.10f, true, .50f, .40f, .75f, .20f, {0xFFE3F6F1, 0xFF8FD3CE, 0xFF45A6AE, 0xFF1F7587}},
        {1.55f, 1.62f, 1.10f, 1.00f, false, .50f, .35f, .70f, .24f, {0xFFCDEFE9, 0xFF6CC4C3, 0xFF2D909E, 0xFF145D72}},
        {.80f, .10f, 2.50f, 2.70f, true, .42f, .35f, .60f, .26f, {0xFFA9E0DB, 0xFF48AAB0, 0xFF1E7589, 0xFF0D475C}},
        {.96f, .08f, 2.20f, 4.40f, true, .30f, .30f, .45f, .28f, {0xFF78C8C7, 0xFF2B8697, 0xFF125468, 0xFF083242}}}},
    {"graphite", "Graphite", {0xFF8D949E, 0xFFC3C8CF, 0xFF666D78}, 5, {
        {1.45f, 1.36f, 1.38f, 1.00f, false, .60f, .35f, .70f, .20f, {0xFFD5D9DF, 0xFF969DA8, 0xFF5B626D, 0xFF363B44}},
        {.62f, .13f, 2.20f, .70f, true, .50f, .40f, .65f, .28f, {0xFFBFC5CD, 0xFF79818D, 0xFF434953, 0xFF282C33}},
        {1.60f, 1.60f, 1.14f, 1.00f, false, .50f, .35f, .65f, .30f, {0xFFA9B0BA, 0xFF626A76, 0xFF363B44, 0xFF1F2228}},
        {.82f, .10f, 2.40f, 2.60f, true, .42f, .35f, .55f, .32f, {0xFF868E9A, 0xFF494F5A, 0xFF292D34, 0xFF17191E}},
        {.98f, .08f, 2.60f, 4.20f, true, .30f, .30f, .40f, .32f, {0xFF636A76, 0xFF343943, 0xFF1D2026, 0xFF101216}}}},
};
int wallpaper_list(int i, const char **id, const char **name) {
    if (i < 0 || i >= (int)ARRAY_LEN(papers)) return 0;
    *id = papers[i].id; *name = papers[i].name;
    return 1;
}
static void rgb(u32 c, float o[3], bool dark) {
    for (int k = 0; k < 3; k++) o[k] = (float)(c >> k * 8 & 255);
    if (!dark) return;
    float l = o[0] * .11f + o[1] * .59f + o[2] * .30f, m = .36f + .10f * l / 255; /* dark version: deeper, but not duller */
    for (int k = 0; k < 3; k++) { static const float cool[3] = {1.14f, .95f, .88f}; float t = (l + (o[k] - l) * 1.30f) * m * cool[k]; o[k] = MAX(t, 0.f); }
}
void wallpaper_draw(struct canvas *c, const char *id, bool dark) {
    const struct paper *p = &papers[0];
    for (int i = 0; i < (int)ARRAY_LEN(papers); i++) if (!strcmp(papers[i].id, id)) p = &papers[i];
    float sky[3][3], ramp[7][4][3];
    float (*col)[7][4] = malloc((size_t)c->w * sizeof *col); /* per column: edge height, 1/slope length, ramp scale, rim strength */
    if (!col) return;
    for (int i = 0; i < 3; i++) rgb(p->sky[i], sky[i], dark);
    for (int i = 0; i < p->n; i++) for (int k = 0; k < 4; k++) rgb(p->s[i].ramp[k], ramp[i][k], dark);
    float H = (float)c->h, asp = (float)c->w / H, shift = asp - 1.6f; /* composed for 16:10; circles stay at the right-hand side */
    for (int x = 0; x < c->w; x++) {
        float u = ((float)x + .5f) / H;
        for (int i = 0; i < p->n; i++) {
            const struct sheet *s = &p->s[i];
            float *o = col[x][i];
            o[2] = 1 / (s->width * (1 + s->sway * (float)sin(u * 2.7f + (float)i * 1.9f)));
            o[3] = s->rim * (.35f + .65f * (.5f + .5f * (float)sin(u * 2.1f + (float)i * 2.3f + 1)));
            if (!s->wave) continue;
            float t = u * s->c + s->d, f = s->b * s->c * (float)cos(t);
            o[0] = s->a + s->b * (float)sin(t);
            o[1] = 1 / fsqrt(1 + f * f);
        }
    }
    static const float bayer[4][4] = {{.03f, .53f, .16f, .66f}, {.78f, .28f, .91f, .41f}, {.22f, .72f, .09f, .59f}, {.97f, .47f, .84f, .34f}};
    float rim = dark ? .62f : 1;
    for (int y = 0; y < c->h; y++) {
        float v = ((float)y + .5f) / H;
        u32 *d = c->px + y * c->stride;
        for (int x = 0; x < c->w; x++) {
            float u = ((float)x + .5f) / H, q[3], t = v + (u / asp - .5f) * .25f;
            t = CLAMP(t, 0.f, 1.f) * 2;
            int a = t < 1 ? 0 : 1;
            t -= (float)a;
            for (int k = 0; k < 3; k++) q[k] = sky[a][k] + (sky[a + 1][k] - sky[a][k]) * t;
            float du = u - shift;
            for (int i = 0; i < p->n; i++) {
                const struct sheet *s = &p->s[i];
                const float *o = col[x][i];
                float e; /* distance behind the edge, in picture heights */
                if (s->wave) e = (v - o[0]) * o[1];
                else { float ex = du - s->a, ey = (v - s->b) * s->d; e = s->c - fsqrt(ex * ex + ey * ey); }
                if (e < -.16f) continue;
                if (e < 0) { float z = 1 + e / .16f; z = s->shade * 1.5f * z * z * z; for (int k = 0; k < 3; k++) q[k] += (ramp[i][3][k] - q[k]) * z; } /* tinted, not grey */
                float cov = e * H + .5f;
                if (cov <= 0) continue;
                float r = e * o[2], m[3];
                r = r < 0 ? 0 : r / (r + .42f) * 1.42f; /* fast at the edge, slow further in */
                r = MIN(r, .9999f) * 3;
                int b = (int)r;
                r -= (float)b;
                r = r * r * (3 - 2 * r);
                float g = e < .05f ? (1 - e / .05f) : 0, l = o[3] * rim * (g * g * g * .22f + (e * H < 2.2f ? (1 - e * H / 2.2f) * .5f : 0));
                for (int k = 0; k < 3; k++) { m[k] = ramp[i][b][k] + (ramp[i][b + 1][k] - ramp[i][b][k]) * r; m[k] += (255 - m[k]) * MAX(l, 0.f); }
                cov = MIN(cov, 1.f);
                for (int k = 0; k < 3; k++) q[k] += (m[k] - q[k]) * cov;
            }
            float n = bayer[y & 3][x & 3];
            d[x] = 0xFF000000u | (u32)(int)(q[2] + n) << 16 | (u32)(int)(q[1] + n) << 8 | (u32)(int)(q[0] + n);
        }
    }
    free(col);
}
