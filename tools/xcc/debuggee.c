/* A program for the tests of the debugger. Its lines are counted there. */
#include <xev.h>

struct point { int x, y; };
struct node { const char *name; struct node *next; struct point at; double weight; unsigned flags : 3; bool on; };
static int calls;
static struct node second = {"second", NULL, {3, 4}, 0.5, 2, true}, first = {"first", &second, {1, 2}, 1.25, 5, false};

static int twice(int n) {
    int r = n * 2;
    calls++;
    return r;
}
static int sum_to(int n) {
    if (n <= 0) return 0;
    int below = sum_to(n - 1);
    return below + n;
}
static int by_size(const void *a, const void *b) {
    const int *x = a, *y = b;
    return *x - *y;
}
int main(int argc, char **argv) {
    int list[5] = {5, 3, 9, 1, 7}, total = 0;
    char letter = 'Q';
    float half = 0.5f;
    struct node *n = &first;
    for (int i = 0; i < 5; i++)
        total += twice(list[i]);
    printf("total %d\n", total);
    sort(list, 5, sizeof *list, by_size);
    int s = sum_to(4);
    printf("sum %d %c %d\n", s, letter, (int)(half * 4));
    while (n) {
        total += n->at.x;
        n = n->next;
    }
    if (argc > 1) printf("%d\n", (int)strlen(argv[2]));
    if (argc > 1) *(volatile int *)16 = total;
    for (volatile int k = 0; argc > 2; k++) { }
    return total & 63;
}
