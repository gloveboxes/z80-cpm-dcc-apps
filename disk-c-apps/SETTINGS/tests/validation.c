#include <assert.h>
#define main settings_main
#include "../SETTINGS.C"
#undef main
int bios(int f, int v) { (void)f; (void)v; return 0; }
int bdos(int f, int v) { (void)f; (void)v; return 13; }
int svc_error_output(int x) { return x; }
int svc_env_get(const char *k, char *v, int n) { (void)k; (void)n; *v = 0; return -20; }
int svc_env_set(const char *k, const char *v) { (void)k; (void)v; return 0; }
int svc_reboot(void) { return 0; }
int svc_models_start(void) { return 0; }
int svc_models_poll_buffer(char *t, int n, int *truncated) { (void)n; *t = 0; *truncated = 0; return 2; }
int main(void) {
    assert(valid(1, "12345678") && !valid(1, "1234567"));
    assert(valid(1, "") && !valid(1, "xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx"));
    assert(valid(2, "192.168.1.2") && !valid(2, "192.168.1.256"));
    assert(!valid(2, "example.com") && !valid(2, "1.2.3.4x"));
    assert(valid(4, "123") && !valid(4, "0") && !valid(4, "4x"));
    assert(valid(5, "2") && valid(5, "default") && !valid(5, "2.1") && !valid(5, "."));
    assert(valid(7, "Sydney,AU") && valid(7, "lat=-90&lon=180"));
    assert(!valid(7, "lat=91&lon=0") && !valid(7, "lat=1&lon=x"));
    assert(valid(8, "metric") && !valid(8, "kelvin"));
    assert(valid(9, "AEST-10") && valid(9, "EST5EDT,M3.2.0/2,M11.1.0/2"));
    assert(!valid(9, "bad zone") && !valid(9, "nonsense") && !valid(9, "UTC99"));
    assert(FIELD_COUNT == 11);
    assert(!strcmp(fields[10].key, "HTTP_BASE_URL") && fields[10].limit == 255);
    assert(valid(10, "https://raw.githubusercontent.com/AzureSphereCloudEnabledAltair8800/RetroGames/refs/heads/main/"));
    assert(valid(10, "not a validated URL"));
    return 0;
}
