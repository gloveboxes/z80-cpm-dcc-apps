/* Exercise the game's persistence code in two CP/M invocations. */
#include <stdio.h>

#define main game_main
#include "../2048.C"
#undef main

int main(void)
{
    if (best_load()) {
        if (best != 9020ul) {
            puts("FAIL: wrong best score");
            return 1;
        }
        puts("PASS: best score restored");
    } else {
        score = 9020ul;
        quit();
        puts("PASS: best score saved");
    }
    return 0;
}
