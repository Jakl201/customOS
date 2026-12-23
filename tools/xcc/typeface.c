/* FreeType in use: draws words with a font and prints the grey values, so another computer can compare them. */
#include <stdio.h>
#include <stdlib.h>
#include <ft2build.h>
#include FT_FREETYPE_H

int main(int argc, char **argv) {
    FT_Library lib;
    FT_Face face;
    if (argc < 4 || FT_Init_FreeType(&lib)) return 1;
    int e = FT_New_Face(lib, argv[1], 0, &face);
    if (e) { printf("error %d\n", e); return 1; }
    printf("%s %s: %ld glyphs\n", face->family_name, face->style_name, face->num_glyphs);
    FT_Set_Pixel_Sizes(face, 0, (FT_UInt)atoi(argv[2]));
    for (const char *p = argv[3]; *p; p++) {
        if (FT_Load_Char(face, (unsigned char)*p, FT_LOAD_RENDER)) { printf("no %c\n", *p); return 1; }
        FT_GlyphSlot g = face->glyph;
        printf("%c %d %d %d %d %ld ", *p, g->bitmap.width, g->bitmap.rows, g->bitmap_left, g->bitmap_top, (long)g->advance.x);
        for (unsigned y = 0; y < g->bitmap.rows; y++) for (unsigned x = 0; x < g->bitmap.width; x++) printf("%02x", g->bitmap.buffer[(int)y * g->bitmap.pitch + (int)x]);
        printf("\n");
    }
    FT_Done_Face(face);
    FT_Done_FreeType(lib);
    return 0;
}
