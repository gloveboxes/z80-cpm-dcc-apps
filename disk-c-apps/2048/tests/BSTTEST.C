/* Exercise score conversion on the Z80 with a simulated ENV service. */
#include <stdio.h>
#include <string.h>
#include "../../../COMMON/DXSVC.H"

static char stored_value[11];
static int fixture_get(const char *key, char *value, int capacity)
{
    int length = strlen(stored_value);
    if (strcmp(key, "GAME_2048_BEST") != 0 || !length || capacity <= length)
        return -20;
    strcpy(value, stored_value);
    return length;
}
static int fixture_set(const char *key, const char *value)
{
    if (strcmp(key, "GAME_2048_BEST") != 0 || strlen(value) > 10) return -1;
    strcpy(stored_value, value);
    return 0;
}
#undef svc_env_get
#undef svc_env_set
#define svc_env_get fixture_get
#define svc_env_set fixture_set
#define main game_main
#include "../2048.C"
#undef main

int main(void)
{
    if (best_load() != 0) return 1;
    best = 9020ul;
    if (!best_save()) return 1;
    best = 0;
    if (best_load() != 1 || best != 9020ul) return 1;
    best = 4294967295ul;
    if (!best_save()) return 1;
    best = 0;
    if (best_load() != 1 || best != 4294967295ul) return 1;
    puts("PASS: ENV score conversion");
    return 0;
}
