/* @NAME@: counts the words of a file, or of what is typed. */
#include <xev.h>
#include "words.h"

int main(int argc, char **argv) {
    struct reader r = {0};
    char line[1024];
    int lines = 0, words = 0;
    if (argc > 1 && (r.fd = open(argv[1], O_RDONLY)) < 0) die("@EXEC@: %s: %s", argv[1], strerror(r.fd));
    while (read_line(&r, line, sizeof line)) { lines++; words += count_words(line); }
    printf("%d lines, %d words\n", lines, words);
    return 0;
}
