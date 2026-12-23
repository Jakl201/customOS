/* clear: Clear the terminal. */
#include <xev.h>

int main(void) { printf("\033[2J\033[H"); return 0; }
