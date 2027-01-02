/* Benchmark the BIOS ABI 1.0 bank-1 shared-pool extent allocator. */
#include <stdio.h>
#include <string.h>
#include "DXSVC.H"

#ifndef ITERATIONS
#define ITERATIONS 512U
#endif
#define TIMER_PORT 0x17

static void start(void)
{
    inp(TIMER_PORT);
    outp(TIMER_PORT, 0);
    outp(TIMER_PORT, 0x40);
}

static unsigned long elapsed(void)
{
    unsigned long value;
    outp(TIMER_PORT, 0x60);
    value = (unsigned long)inp(TIMER_PORT);
    value |= (unsigned long)inp(TIMER_PORT) << 8;
    value |= (unsigned long)inp(TIMER_PORT) << 16;
    value |= (unsigned long)inp(TIMER_PORT) << 24;
    return value;
}

static int measure(unsigned int bytes, unsigned long *ms)
{
    unsigned int i, free_before = bnk_available();
    bnk_handle_t handle;
    int success = 1;
    /* Warm up and verify size/cleanup before starting the stopwatch. */
    handle = bnk_alloc(bytes);
    if (!handle || bnk_size(handle) != bytes ||
        !bnk_free(handle) || bnk_available() != free_before)
        return 0;
    start();
    for (i = 0; i < ITERATIONS; ++i)
    {
        handle = bnk_alloc(bytes);
        if (!handle || !bnk_free(handle))
        {
            success = 0;
            break;
        }
    }
    *ms = elapsed();
    return success && *ms != 0xFFFFFFFFUL && bnk_available() == free_before;
}

static void cell(unsigned long ms)
{
    if (!ms)
        printf("<1 ms");
    else
        printf("%lu ms; %lu us/pair", ms, ms * 1000UL / ITERATIONS);
}

static int cases(void)
{
    unsigned int i;
    unsigned int sizes[3];
    unsigned long ms;
    sizes[0] = 256;
    sizes[1] = 1024;
    sizes[2] = 2048U;
    for (i = 0; i < 3; ++i)
    {
        if (!measure(sizes[i], &ms))
            return 0;
        printf("%u bytes | Bank 1: ", sizes[i]);
        cell(ms);
        putchar('\n');
    }
    return 1;
}

int main(void)
{
    bnk_handle_t prefix;
    bnk_handle_t holes[8];
    unsigned int i;
    unsigned int free_before;
    int success;
    puts("ALLOCPRF: bank-1 extent allocator performance.");
    printf("%u allocate/free pairs per measurement; bank-1 extent allocation and free.\n", ITERATIONS);
    puts("Times include allocation, free, loop and result checks; no payload copies.");
    puts("Warm-up, size/free-space checks and printing are outside timing.");
    free_before = bnk_available();
    if (free_before != BIO_HEAP_BYTES)
    {
        puts("FAIL: benchmark requires an empty heap; existing allocations preserved.");
        return 1;
    }
    puts("Case: empty heap.");
    success = cases();
    prefix = 0;
    if (success)
    {
        prefix = bnk_alloc(1024U);
        if (!prefix)
            success = 0;
        else
        {
            puts("Case: first 1 KiB occupied.");
            success = cases();
        }
    }
    if (!bnk_free(prefix) || bnk_available() != free_before)
        success = 0;
    memset(holes, 0, sizeof(holes));
    if (success)
    {
        for (i = 0; i < 8; ++i)
        {
            holes[i] = bnk_alloc(256);
            if (!holes[i])
            {
                success = 0;
                break;
            }
        }
        for (i = 0; i < 8; i += 2)
        {
            if (!bnk_free(holes[i]))
                success = 0;
            holes[i] = 0;
        }
        if (success)
        {
            puts("Case: four small holes separated by live allocations.");
            success = cases();
        }
    }
    for (i = 0; i < 8; ++i)
        if (!bnk_free(holes[i]))
            success = 0;
    if (bnk_available() != free_before)
        success = 0;
    if (!success)
    {
        puts("FAIL: allocation, cleanup, or millisecond stopwatch.");
        return 1;
    }
    puts("PASS: allocator benchmark complete; heap restored.");
    return 0;
}
