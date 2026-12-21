#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static size_t test_fwrite(const void *buffer, size_t size, size_t count,
    FILE *file);
static int test_remove(const char *name);
int kbhit(void);
int getch(void);
int inp(int port);
int outp(int port, int value);

#define fwrite test_fwrite
#define remove test_remove
#define main fstest_main
#include "../fstest.c"
#undef main
#undef remove
#undef fwrite

static int corrupt_side;
static int corruption_injected;
static int stop_now;
static int stop_key;
static int fail_remove;

static size_t test_fwrite(const void *buffer, size_t size, size_t count,
    FILE *file)
{
    long position = ftell(file);
    size_t written = fwrite(buffer, size, count, file);

    if (corrupt_side && !corruption_injected && size == 1 &&
        count == BLOCK_SIZE && position > 0 && position < BLOCK_SIZE)
    {
        long untouched = corrupt_side == 1 ? 0L : 2L * BLOCK_SIZE - 1L;
        int byte;

        assert(fseek(file, untouched, SEEK_SET) == 0);
        byte = fgetc(file);
        assert(byte != EOF);
        assert(fseek(file, untouched, SEEK_SET) == 0);
        assert(fputc(byte ^ 1, file) != EOF);
        assert(fseek(file, position + (long)written, SEEK_SET) == 0);
        corruption_injected = 1;
    }
    return written;
}

static int test_remove(const char *name)
{
    if (fail_remove)
    {
        errno = EACCES;
        return -1;
    }
    return remove(name);
}

int kbhit(void) { return stop_now; }
int getch(void) { stop_now = 0; return stop_key; }
int inp(int port) { (void)port; return DISK_STATUS_READY; }
int outp(int port, int value) { (void)port; return value; }
int svc_error_output(int enabled) { return enabled; }
int svc_operation_send(int group, int operation, const void *request,
    int request_length, void *response, int capacity)
{
    unsigned char *bytes = response;
    (void)group;
    (void)operation;
    (void)request;
    (void)request_length;
    assert(capacity == 2);
    bytes[0] = 0x34;
    bytes[1] = 0x12;
    return 2;
}

static void reset_test(void)
{
    memset(generation, 0, sizeof(generation));
    memset(random_write_seen, 0, sizeof(random_write_seen));
    memset(random_read_seen, 0, sizeof(random_read_seen));
    memset(cross_boundary_seen, 0, sizeof(cross_boundary_seen));
    random_state = 1UL;
    random_seed = 0UL;
    seek_operations = write_operations = read_operations = 0UL;
    bytes_written = bytes_read = flush_operations = 0UL;
    writes_during_test = reads_during_test = 0;
    unique_writes = unique_reads = unique_cross_boundaries = 0;
    cross_boundary_tests = data_errors = io_errors = completed_iterations = 0;
    stop_reason = test_file_created = test_file_removed = seed_initialized = 0;
    corrupt_side = corruption_injected = stop_now = stop_key = fail_remove = 0;
}

static void check_cross_boundary(int side)
{
    FILE *file;

    reset_test();
    file = tmpfile();
    assert(file != NULL);
    assert(write_block(file, 0U, 0U, 0U));
    assert(write_block(file, 1U, 0U, 0U));
    corrupt_side = side;
    if (side)
    {
        assert(!test_cross_boundary(file, 1U, 1U));
        assert(corruption_injected && data_errors == 1U);
    }
    else
    {
        assert(test_cross_boundary(file, 1U, 1U));
        assert(verify_block(file, 0U, 1U, 1));
        assert(verify_block(file, 1U, 1U, 1));
        assert(data_errors == 0U);
    }
    assert(fclose(file) == 0);
}

static void check_existing_file(void)
{
    FILE *file;
    char content[9] = {0};

    reset_test();
    file = fopen(FILE_NAME, "wb");
    assert(file != NULL);
    assert(fwrite("keep me!", 1, 8, file) == 8);
    assert(fclose(file) == 0);
    assert(!test_file_available());
    file = fopen(FILE_NAME, "rb");
    assert(file != NULL);
    assert(fread(content, 1, 8, file) == 8);
    assert(memcmp(content, "keep me!", 8) == 0);
    assert(fclose(file) == 0);
    assert(remove(FILE_NAME) == 0);
}

static void check_existing_corruption(void)
{
    FILE *file;
    unsigned long writes_before;

    reset_test();
    file = tmpfile();
    assert(file != NULL);
    assert(write_block(file, 0U, 0U, 0U));
    assert(write_block(file, 1U, 0U, 0U));
    assert(fseek(file, 20L, SEEK_SET) == 0);
    assert(fputc(0, file) != EOF);
    writes_before = write_operations;
    assert(!test_cross_boundary(file, 1U, 1U));
    assert(data_errors == 1U && write_operations == writes_before);
    assert(fclose(file) == 0);
}

static void check_cancellation(int key, int delete_fails)
{
    FILE *capture;
    int original_stdout;
    char output[2048];
    size_t length;

    reset_test();
    capture = tmpfile();
    assert(capture != NULL);
    fflush(stdout);
    original_stdout = dup(fileno(stdout));
    assert(original_stdout >= 0);
    assert(dup2(fileno(capture), fileno(stdout)) >= 0);
    stop_now = 1;
    stop_key = key;
    fail_remove = delete_fails;
    assert(fstest_main() != 0);
    fflush(stdout);
    assert(dup2(original_stdout, fileno(stdout)) >= 0);
    assert(close(original_stdout) == 0);
    assert(fseek(capture, 0L, SEEK_SET) == 0);
    length = fread(output, 1, sizeof(output) - 1, capture);
    output[length] = '\0';
    if (delete_fails)
    {
        assert(strstr(output, "Status: FAIL") != NULL);
        assert(strstr(output, "could not delete") != NULL);
        assert(strstr(output, "FSTEST.DAT: retained") != NULL);
    }
    else
    {
        assert(strstr(output, key == 3 ? "Status: stopped by Ctrl+C" :
            "Status: stopped by Escape") != NULL);
        assert(strstr(output, "FSTEST.DAT: deleted") != NULL);
    }
    assert(fclose(capture) == 0);
    if (delete_fails)
        assert(remove(FILE_NAME) == 0);
    else
    {
        errno = 0;
        assert(fopen(FILE_NAME, "rb") == NULL && errno == ENOENT);
    }
}

static void check_reopened_file(void)
{
    FILE *file;
    unsigned int block;

    reset_test();
    file = fopen(FILE_NAME, "wb+");
    assert(file != NULL);
    for (block = 0U; block < BLOCK_COUNT; ++block)
        assert(write_block(file, block, 0U, 0U));
    assert(fclose(file) == 0);

    file = fopen(FILE_NAME, "rb+");
    assert(file != NULL);
    assert(fseek(file, 65544L, SEEK_SET) == 0);
    assert(fputc(0, file) != EOF);
    assert(fclose(file) == 0);

    file = fopen(FILE_NAME, "rb");
    assert(file != NULL);
    assert(!verify_complete_file(file));
    assert(data_errors == 1U);
    assert(fclose(file) == 0);
    assert(remove(FILE_NAME) == 0);
}

int main(void)
{
    char directory[] = "/tmp/fstest-host-XXXXXX";
    char original[4096];

    assert(getcwd(original, sizeof(original)) != NULL);
    assert(mkdtemp(directory) != NULL);
    assert(chdir(directory) == 0);
    check_cross_boundary(0);
    check_cross_boundary(1);
    check_cross_boundary(2);
    check_existing_corruption();
    check_existing_file();
    check_cancellation(27, 0);
    check_cancellation(3, 0);
    check_cancellation(27, 1);
    check_reopened_file();
    assert(chdir(original) == 0);
    assert(rmdir(directory) == 0);
    puts("FSTEST host regressions passed.");
    return 0;
}
