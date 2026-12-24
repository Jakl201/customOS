#pragma once
#define XEV_STDIO_H
#include <stddef.h>
#include <stdarg.h>
#ifdef __cplusplus
extern "C" {
#endif
#define EOF (-1)
#define BUFSIZ 4096
#define FILENAME_MAX 512
#define FOPEN_MAX 60
#define L_tmpnam 32
#define TMP_MAX 1000000
#define _IOFBF 0
#define _IOLBF 1
#define _IONBF 2
#ifndef SEEK_SET
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
#endif
typedef struct xev_file FILE;
typedef long fpos_t;
#define stdin stdin
#define stdout stdout
#define stderr stderr
extern FILE *stdin, *stdout, *stderr; /* stdout is what printf of <xev.h> writes to as well */
#ifdef __clang__
#define XEV_FORMAT(a, b) __attribute__((format(printf, a, b)))
#else
#define XEV_FORMAT(a, b)
#endif
FILE *fopen(const char *path, const char *mode);
FILE *fdopen(int fd, const char *mode);
FILE *freopen(const char *path, const char *mode, FILE *f);
FILE *tmpfile(void);
FILE *fmemopen(void *b, size_t n, const char *mode), *open_memstream(char **b, size_t *n); /* a file in memory: of n bytes, or one that grows and that the program frees after fclose() */
FILE *popen(const char *command, const char *mode); /* "r" or "w" */
int pclose(FILE *f);
int fclose(FILE *f), fflush(FILE *f), fileno(FILE *f), feof(FILE *f), ferror(FILE *f);
void clearerr(FILE *f), rewind(FILE *f), setbuf(FILE *f, char *b), perror(const char *s);
int setvbuf(FILE *f, char *b, int mode, size_t n);
size_t fread(void *p, size_t size, size_t n, FILE *f), fwrite(const void *p, size_t size, size_t n, FILE *f);
int fgetc(FILE *f), ungetc(int c, FILE *f), getchar(void), fputc(int c, FILE *f), getc(FILE *f), putc(int c, FILE *f), putchar(int c), fputs(const char *s, FILE *f), puts(const char *s);
#define getc(f) fgetc(f)
void flockfile(FILE *f), funlockfile(FILE *f); /* every file has a lock that all functions take; a thread can hold it for longer */
int ftrylockfile(FILE *f), getc_unlocked(FILE *f), getchar_unlocked(void), putc_unlocked(int c, FILE *f), putchar_unlocked(int c);
#define putc(c, f) fputc(c, f)
char *fgets(char *s, int n, FILE *f);
long getline(char **s, size_t *cap, FILE *f), getdelim(char **s, size_t *cap, int end, FILE *f);
int fseek(FILE *f, long at, int from), fgetpos(FILE *f, fpos_t *at), fsetpos(FILE *f, const fpos_t *at), fseeko(FILE *f, long at, int from);
long ftell(FILE *f), ftello(FILE *f);
int printf(const char *fmt, ...) XEV_FORMAT(1, 2);
int fprintf(FILE *f, const char *fmt, ...) XEV_FORMAT(2, 3);
int sprintf(char *s, const char *fmt, ...) XEV_FORMAT(2, 3);
int snprintf(char *s, size_t n, const char *fmt, ...) XEV_FORMAT(3, 4);
int asprintf(char **s, const char *fmt, ...) XEV_FORMAT(2, 3);
int dprintf(int fd, const char *fmt, ...) XEV_FORMAT(2, 3);
int vprintf(const char *fmt, va_list ap), vfprintf(FILE *f, const char *fmt, va_list ap), vsprintf(char *s, const char *fmt, va_list ap);
int vsnprintf(char *s, size_t n, const char *fmt, va_list ap), vasprintf(char **s, const char *fmt, va_list ap);
int scanf(const char *fmt, ...), fscanf(FILE *f, const char *fmt, ...), sscanf(const char *s, const char *fmt, ...);
int vscanf(const char *fmt, va_list ap), vfscanf(FILE *f, const char *fmt, va_list ap), vsscanf(const char *s, const char *fmt, va_list ap);
int remove(const char *path);
#ifndef XEV_H /* there it returns a negative error */
int rename(const char *from, const char *to);
#endif
char *tmpnam(char *s);
#ifdef __cplusplus
}
#endif
