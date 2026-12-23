/* Pictures in files: PNG, JPEG and BMP. Reading looks at the content, writing at the ending of the name. Programs that call this grow by libpng, libjpeg-turbo and zlib. */
#pragma once
#include <gfx.h>

#define PICTURE_MAX 16384                       /* pixels on a side; and not more than 64 million altogether */
bool picture_decode(const u8 *data, size_t n, int fit, struct canvas *c); /* fit: large JPEG pictures may come out smaller, but not below fit pixels on the longer side; 0: as they are */
bool picture_name(const char *name);            /* does the name look like one of these? The address of a web page may have ?more behind */
bool picture_load(const char *path, struct canvas *c);
bool picture_small(const char *path, int fit, struct canvas *c); /* for thumbnails: much faster with photographs */
int  picture_save(const char *path, const struct canvas *c);     /* .png without loss, .jpg, everything else BMP */
int  picture_save_quick(const char *path, const struct canvas *c); /* PNG in a seventh of the time and a little larger, for screenshots */
void picture_ground(struct canvas *c, u32 colour);               /* puts a colour below what is transparent */
