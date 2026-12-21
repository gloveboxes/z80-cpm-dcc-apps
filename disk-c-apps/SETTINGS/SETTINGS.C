#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <stdarg.h>
#include "../../COMMON/DXSVC.H"

extern int bdos(int function, int value);
extern int bios(int function, int value);

struct field { const char *key, *label; unsigned char limit, secret; };
static const struct field fields[] = {
    {"WIFI_SSID", "Wi-Fi SSID", 32, 0},
    {"WIFI_PASSWORD", "Wi-Fi password", 64, 1},
    {"CHAT_SERVER_IP", "Ollama server IPv4", 15, 0},
    {"CHAT_MODEL", "Ollama model", 64, 0},
    {"CHAT_MAX_TOKENS", "Maximum reply tokens (1-4096)", 8, 0},
    {"CHAT_TEMPERATURE", "Temperature (0-2 or default)", 8, 0},
    {"OWM_KEY", "OpenWeatherMap API key", 40, 1},
    {"OWM_LOCATION", "Weather location", 64, 0},
    {"OWM_UNITS", "Weather units", 12, 0},
    {"TZ", "Timezone", 255, 0},
    {"HTTP_BASE_URL", "FT server base URL", 255, 0}
};
enum { FIELD_COUNT = sizeof(fields) / sizeof(fields[0]) };
static char line[257], value[256], models[1042];
static const char *const weather_units[] = {"metric", "imperial", "standard"};
enum { WEATHER_UNIT_COUNT = sizeof(weather_units) / sizeof(weather_units[0]) };

/* BIOS output preserves typeahead while BDOS 6 polls for masked input. */
static void say_char(int ch)
{
    if (ch == '\n') bios(4, '\r');
    bios(4, ch);
}

static void say(const char *text)
{
    while (*text) say_char((unsigned char)*text++);
}

static void say_line(const char *text)
{
    say(text);
    say_char('\n');
}

/* The menu uses only strings and small nonnegative decimal integers. */
static void say_number(unsigned value)
{
    unsigned tens = value / 10;
    if (tens) say_number(tens);
    say_char('0' + value - tens * 10);
}

static void sayf(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    while (*format) {
        if (*format != '%') {
            say_char(*format++);
            continue;
        }
        ++format;
        if (*format == 's') say(va_arg(args, const char *));
        else if (*format == 'd') say_number((unsigned)va_arg(args, int));
        if (*format) ++format;
    }
    va_end(args);
}

static int take(const char **text, char ch)
{
    if (**text != ch) return 0;
    ++*text;
    return 1;
}

static int decimal(const char **text, unsigned limit)
{
    const char *p = *text;
    unsigned n = 0;
    unsigned char count = 0;
    while (isdigit((unsigned char)*p)) {
        if (count == 3) return -1;
        ++count;
        n = n * 10 + (*p++ - '0');
        if (n > limit) return -1;
    }
    if (!count) return -1;
    *text = p;
    return (int)n;
}

static int menu_number(const char *text)
{
    int n = decimal(&text, 999);
    return *text ? -1 : n;
}

/* Return 0 for an overlong line; consume the whole line before retrying. */
static int read_line(int limit, int secret)
{
    char *next = line, *end = line + limit;
    unsigned char ch, overflow = 0;
    for (;;) {
        do { ch = (unsigned char)bdos(6, 255); } while (!ch);
        if (ch == 13 || ch == 10) break;
        if (ch == 8 || ch == 127) {
            if (overflow) continue;
            if (next != line) { --next; say("\b \b"); }
        } else if (ch >= 32 && ch < 127) {
            if (next != end && !overflow) { *next++ = ch; say_char(secret ? '*' : ch); }
            else overflow = 1;
        }
    }
    *next = 0; say_char('\n');
    return !overflow;
}

static int ipv4(const char *s)
{
    unsigned char i;
    for (i = 0; i < 4; ++i) {
        if (decimal(&s, 255) < 0) return 0;
        if (i != 3 && !take(&s, '.')) return 0;
    }
    return !*s;
}

/* Validate a signed decimal without target floating-point rounding. */
static const char *number(const char *s, int low, int high, char end)
{
    int limit = take(&s, '-') ? -low : high;
    int whole = 0;
    unsigned char digit = 0, dot = 0, fraction = 0;
    while (*s != end) {
        if (*s >= '0' && *s <= '9') {
            digit = 1;
            if (dot) {
                if (*s != '0') fraction = 1;
            } else {
                whole = whole * 10 + (*s - '0');
                if (whole > limit) return NULL;
            }
        } else if (*s == '.' && !dot) dot = 1;
        else return NULL;
        ++s;
    }
    return digit && (whole < limit || !fraction) ? s : NULL;
}

/* POSIX TZ: standard offset [daylight [offset] [,start,end]]. */
static int tz_name(const char **p)
{
    const char *s = *p, *start;
    if (*s == '<') {
        start = ++s;
        while (isalnum((unsigned char)*s) || *s == '+' || *s == '-') ++s;
        if (*s != '>' || s - start < 3) return 0;
        ++s;
    } else {
        while (isalpha((unsigned char)*s)) ++s;
        if (s - *p < 3) return 0;
    }
    *p = s;
    return 1;
}

static int tz_time(const char **p, unsigned maxhour)
{
    unsigned char parts = 2;
    if (!take(p, '+')) take(p, '-');
    if (decimal(p, maxhour) < 0) return 0;
    while (parts && take(p, ':')) {
        if (decimal(p, 59) < 0) return 0;
        --parts;
    }
    return 1;
}

static int tz_rule(const char **p)
{
    if (take(p, 'M')) {
        if (decimal(p, 12) < 1 || !take(p, '.')) return 0;
        if (decimal(p, 5) < 1 || !take(p, '.')) return 0;
        if (decimal(p, 6) < 0) return 0;
    } else {
        int first_day = take(p, 'J');
        if (decimal(p, 365) < first_day) return 0;
    }
    return !take(p, '/') || tz_time(p, 167);
}

static int timezone_valid(const char *p)
{
    if (!tz_name(&p) || !tz_time(&p, 24)) return 0;
    if (!*p) return 1;
    if (!tz_name(&p)) return 0;
    if (*p && *p != ',' && !tz_time(&p, 24)) return 0;
    if (!*p) return 1;
    if (!take(&p, ',') || !tz_rule(&p) || !take(&p, ',') || !tz_rule(&p)) return 0;
    return !*p;
}

static int fixed_timezone(void)
{
    const char *hours = line + 1, *p = hours, *minutes;
    if (decimal(&p, 23) < 0 || p - hours > 2) return 0;
    if (take(&p, ':')) {
        minutes = p;
        if (decimal(&p, 59) < 0 || p - minutes != 2) return 0;
    }
    if (*p) return 0;
    memcpy(value, "UTC", 3);
    strcpy(value + 3, line);
    value[3] = line[0] == '+' ? '-' : '+';
    return 1;
}

static int valid(unsigned char f, const char *s)
{
    unsigned n = strlen(s);
    if (n > fields[f].limit) return 0;
    if (!n) return 1;
    if (f == 1) {
        if (n >= 8 && n <= 63) return 1;
        if (n != 64) return 0;
        while (*s) if (!isxdigit((unsigned char)*s++)) return 0;
    } else if (f == 2) return ipv4(s);
    else if (f == 4) {
        unsigned tokens = 0;
        while (*s) {
            if (!isdigit((unsigned char)*s)) return 0;
            tokens = tokens * 10 + (*s++ - '0');
            if (tokens > 4096) return 0;
        }
        return tokens != 0;
    } else if (f == 5) return !strcmp(s, "default") || number(s, 0, 2, '\0');
    else if (f == 7 && !strncmp(s, "lat=", 4)) {
        const char *p = number(s + 4, -90, 90, '&');
        return p && !strncmp(p, "&lon=", 5) && number(p + 5, -180, 180, '\0');
    } else if (f == 8) {
        unsigned char i;
        for (i = 0; i < WEATHER_UNIT_COUNT; ++i)
            if (!strcmp(s, weather_units[i])) return 1;
        return 0;
    } else if (f == 9) return timezone_valid(s);
    else if (f == 3 || f == 6) {
        while (*s) {
            unsigned char ch = *s++;
            if (ch <= 32 || ch >= 127) return 0;
        }
    }
    return 1;
}

static int choose_weather_units(void)
{
    unsigned char i, choice;
    for (i = 0; i < WEATHER_UNIT_COUNT; ++i)
        sayf("%d. %s\n", i + 1, weather_units[i]);
    for (;;) {
        say("Unit number, or 0 to leave unset: ");
        if (read_line(1, 0)) {
            if (!line[0] || line[0] == '0') return 0;
            choice = line[0] - '1';
            if (choice < WEATHER_UNIT_COUNT) {
                strcpy(line, weather_units[choice]);
                return 1;
            }
        }
        say_line("Invalid selection.");
    }
}

static void save(const char *key, const char *setting)
{
    say_line(svc_env_set(key, setting) < 0 ? "Save failed." : "Saved.");
}

static void edit(unsigned char f)
{
    const struct field *field = &fields[f];
    const char *setting = line;
    int rc = svc_env_get(field->key, value, sizeof(value));
    if (rc < 0 && rc != -20) { sayf("Cannot read setting (%d).\n", rc); return; }
    sayf("%s [%s]%s\n", field->label,
           field->secret ? (value[0] ? "set" : "not set") : (value[0] ? value : "not set"),
           f == 9 && value[0] ? " (POSIX TZ; offset sign reversed)" : "");
    if (f == 8 && !value[0]) {
        if (!choose_weather_units()) return;
    } else {
        if (f == 9) say_line("Fixed UTC offset (+0 for UTC, +11, or -03:30; no daylight saving) or POSIX TZ.");
        say("Enter a value, blank to keep, or /clear to clear: ");
        if (!read_line(field->limit, field->secret)) { say_line("Input too long."); return; }
        if (!line[0]) return;
        if (!strcmp(line, "/clear")) line[0] = 0;
    }
    if (f == 9 && (line[0] == '+' || line[0] == '-')) {
        if (!fixed_timezone()) { say_line("Invalid UTC offset; use +H[:MM] or -H[:MM]."); return; }
        setting = value;
    } else if (!valid(f, line)) { say_line("Invalid value."); return; }
    save(field->key, setting);
    memset(line, 0, sizeof(line));
}

static void choose_model(void)
{
    int state, truncated, count = 0, selected;
    char *p, *end;

    state = svc_env_get("CHAT_SERVER_IP", value, sizeof(value));
    if (state < 0 && state != -20) {
        sayf("Cannot read Ollama server IP (error %d).\n", -state);
        return;
    }
    if (!value[0]) {
        say_line("Ollama server IP is not set. Set option 3 first.");
        return;
    }
    if (!ipv4(value)) {
        say_line("Invalid Ollama server IP. Correct it in option 3.");
        return;
    }
    sayf("Fetching models from %s...\n", value);

    state = svc_env_get("CHAT_MODEL", value, sizeof(value));
    if (state < 0 && state != -20) {
        sayf("Cannot read current model (error %d).\n", -state);
        return;
    }
    sayf("Current model: %s\n", value[0] ? value : "not set");

    state = svc_models_start();
    if (state < 0) {
        if (state == -2 || state == -5)
            sayf("Model discovery is unavailable (service error %d).\n", -state);
        else if (state == -6)
            say_line("Chat service is busy. Try again.");
        else
            sayf("Cannot start model listing (service error %d).\n", -state);
    } else {
        do {
            state = svc_models_poll_buffer(models, sizeof(models), &truncated);
        } while (state == 1);

        if (state == 3) {
            sayf("Cannot list models: %s\n", models);
        } else if (state != 2) {
            sayf("Cannot list models (service error %d).\n", state < 0 ? -state : state);
        } else {
            if (truncated) say_line("Model list truncated.");
            if (!models[0]) say_line("No models found.");
            p = models;
            while (*p) {
                end = strchr(p, ',');
                if (end) *end = 0;
                sayf("%d. %s\n", ++count, p);
                if (!end) break;
                p = end + 1;
            }
        }
    }

    for (;;) {
        say("Model number, M for manual entry, or 0 to keep current: ");
        if (!read_line(3, 0)) {
            say_line("Invalid selection.");
            continue;
        }
        if (!line[0]) return;
        if (!line[1]) {
            if (line[0] == '0') return;
            if (line[0] == 'm' || line[0] == 'M') {
                edit(3);
                return;
            }
        }
        selected = menu_number(line);
        if (selected >= 1 && selected <= count) break;
        say_line("Invalid selection.");
    }

    p = models;
    while (--selected) p += strlen(p) + 1;
    save("CHAT_MODEL", p);
}

static int reboot_system(void)
{
    say_line("Reboot the system to apply Wi-Fi changes? (y/N)");
    if (!read_line(1, 0) || (line[0] != 'y' && line[0] != 'Y')) {
        say_line("Reboot cancelled.");
        return 0;
    }
    say_line("Rebooting...");
    if (svc_reboot() < 0) {
        say_line("Reboot failed.");
        return 0;
    }
    return 1;
}

int main(void)
{
    unsigned char i;
    int choice;
    svc_error_output(0);
    say_line("System settings");
    for (;;) {
        say_line("\nSelect a setting:");
        for (i = 0; i < FIELD_COUNT; ++i) sayf("%d. %s\n", i + 1, fields[i].label);
        sayf("%d. Reboot system\n0. Exit\n", FIELD_COUNT + 1);
        say("> ");
        if (!read_line(2, 0)) continue;
        choice = menu_number(line);
        if (choice < 0) continue;
        if (!choice) break;
        if (choice == 4) choose_model();
        else if (choice == FIELD_COUNT + 1) { if (reboot_system()) return 0; }
        else if (choice >= 1 && choice <= FIELD_COUNT) edit(choice - 1);
    }
    say_line("Wi-Fi changes take effect after reboot.");
    return 0;
}
