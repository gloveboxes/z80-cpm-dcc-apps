#include <stdio.h>
#include "DXSVC.H"

enum {
    STEP_COUNT = 7,
    DEFAULT_BRIGHTNESS = 7,
    MAX_BRIGHTNESS = 15,
    TIMER_ID = 0,
    TEST_DELAY_MS = 1000,
    COUNT_DELAY_MS = 10
};

static int show_step(int step)
{
    switch (step) {
    case 0:
        puts("Decimal: 42 (right aligned)");
        return led_dec(42);
    case 1:
        puts("Decimal: -999");
        return led_dec(-999);
    case 2:
        puts("Hex: BEEF");
        return led_hex(0xBEEFu);
    case 3:
        puts("Text: TEST");
        return led_text("TEST");
    case 4:
        puts("Text with decimal point: 12.34");
        return led_text("12.34");
    case 5:
        puts("Brightness: 0 (minimum), with 12.34 still displayed");
        return led_bright(0);
    case 6:
        puts("Brightness: 15 (maximum), with 12.34 still displayed");
        return led_bright(MAX_BRIGHTNESS);
    }
    return 0;
}

static int wait_or_quit(unsigned duration)
{
    int key;

    svc_start_timer(TIMER_ID, duration);
    while (svc_timer_active(TIMER_ID)) {
        if (kbhit()) {
            key = getch();
            if (key == 'q' || key == 'Q')
                return 0;
        }
    }
    return 1;
}

static int run_test(void)
{
    int step, sound_available;
    unsigned value;

    if (!led_bright(DEFAULT_BRIGHTNESS))
        return 0;
    for (step = 0; step < STEP_COUNT; ++step) {
        if (!show_step(step))
            return 0;
        if (!wait_or_quit(TEST_DELAY_MS))
            return 1;
    }

    if (!led_bright(MAX_BRIGHTNESS))
        return 0;
    sound_available = snd_init();
    if (!sound_available)
        puts("Sound unavailable.");

    puts("Counting in hex from 0000 to FFFF.");
    for (value = 0; ; ++value) {
        if (!led_hex(value))
            return 0;
        if (sound_available && (value & 0xffu) == 0xffu)
            snd_tone(1, 1000, 25);
        if (!wait_or_quit(COUNT_DELAY_MS)) {
            if (sound_available)
                snd_stop();
            return 1;
        }
        if (value == 0xffffu)
            return 1;
    }
}

int main(void)
{
    int ok;

    if (!led_present()) {
        puts("No VK16K33 display detected.");
        return 1;
    }

    puts("LEDTEST  Q quits.");
    ok = run_test();

    if (!led_clear())
        ok = 0;
    if (!led_bright(DEFAULT_BRIGHTNESS))
        ok = 0;
    if (!ok)
        puts("A display command was skipped.");
    return ok ? 0 : 1;
}
