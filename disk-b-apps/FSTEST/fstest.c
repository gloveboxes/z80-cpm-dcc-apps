#include <errno.h>
#include <stdio.h>
#include "../../COMMON/DXSVC.H"

#define FILE_NAME "FSTEST.DAT"
#define BLOCK_SIZE 128U
#define BLOCK_COUNT 960U
#define ITERATIONS 10000U
#define FILE_SIZE ((unsigned long)BLOCK_SIZE * BLOCK_COUNT)
#define PROGRESS_INTERVAL 500U
#define DISK_COMMAND_PORT 0x10
#define DISK_COMMAND_FLUSH 0x05
#define DISK_STATUS_READY 0x01
#define DISK_STATUS_BUSY 0x08
#define DISK_STATUS_ERROR 0x80
#define DISK_FLUSH_POLLS 100000UL

static unsigned char io_block[BLOCK_SIZE];
static unsigned int generation[BLOCK_COUNT];
static unsigned char random_write_seen[BLOCK_COUNT];
static unsigned char random_read_seen[BLOCK_COUNT];
static unsigned char cross_boundary_seen[BLOCK_COUNT];
static unsigned long random_state;
static unsigned long random_seed;

static unsigned long seek_operations;
static unsigned long write_operations;
static unsigned long read_operations;
static unsigned long bytes_written;
static unsigned long bytes_read;
static unsigned long flush_operations;
static unsigned int writes_during_test;
static unsigned int reads_during_test;
static unsigned int unique_writes;
static unsigned int unique_reads;
static unsigned int unique_cross_boundaries;
static unsigned int cross_boundary_tests;
static unsigned int data_errors;
static unsigned int io_errors;
static unsigned int completed_iterations;
static int stop_reason;
static int test_file_created;
static int test_file_removed;
static int seed_initialized;

static int initialize_random_seed(void)
{
    unsigned char bytes[4];
    int diagnostics;
    int result;
    unsigned long seed;

    diagnostics = svc_error_output(0);
    result = svc_operation_send(SERVICE_GROUP_UTILITY, 0, NULL, 0,
        bytes, 2);
    if (result == 2)
        result = svc_operation_send(SERVICE_GROUP_UTILITY, 0, NULL, 0,
            bytes + 2, 2);
    svc_error_output(diagnostics);
    if (result != 2)
    {
        ++io_errors;
        printf("ERROR: Pico random seed unavailable (service result %d).\n",
            result);
        fflush(stdout);
        return 0;
    }

    seed = (unsigned long)bytes[0] |
        ((unsigned long)bytes[1] << 8) |
        ((unsigned long)bytes[2] << 16) |
        ((unsigned long)bytes[3] << 24);
    random_seed = seed;
    random_state = seed;
    seed_initialized = 1;
    printf("Random seed: %08lx (Pico utility service).\n", random_state);
    fflush(stdout);
    return 1;
}

static int flush_storage(unsigned int iteration)
{
    unsigned int status;
    unsigned long polls;

    outp(DISK_COMMAND_PORT, DISK_COMMAND_FLUSH);
    ++flush_operations;
    for (polls = 0UL; polls < DISK_FLUSH_POLLS; ++polls)
    {
        status = inp(DISK_COMMAND_PORT);
        if (status & DISK_STATUS_ERROR)
        {
            ++io_errors;
            printf("ERROR: flash flush failed at iteration %u, "
                "status %02x.\n", iteration, status);
            fflush(stdout);
            return 0;
        }
        if ((status & DISK_STATUS_READY) &&
            !(status & DISK_STATUS_BUSY))
            return 1;
    }
    ++io_errors;
    printf("ERROR: flash flush timed out at iteration %u.\n", iteration);
    fflush(stdout);
    return 0;
}

static unsigned int next_random(void)
{
    random_state = random_state * 1103515245UL + 12345UL;
    return (unsigned int)(random_state >> 8);
}

static unsigned char signature_byte(unsigned int block,
    unsigned int version, unsigned int offset)
{
    unsigned int value;

    value = block * 29U + version * 17U + offset * 13U;
    value ^= (block >> 8) ^ (version >> 8);
    return (unsigned char)(value ^ 0xA5U);
}

static unsigned char expected_byte(unsigned int block,
    unsigned int version, unsigned int offset)
{
    switch (offset)
    {
        case 0U: return 'F';
        case 1U: return 'S';
        case 2U: return 'T';
        case 3U: return '1';
        case 4U: return (unsigned char)block;
        case 5U: return (unsigned char)(block >> 8);
        case 6U: return (unsigned char)version;
        case 7U: return (unsigned char)(version >> 8);
        default: return signature_byte(block, version, offset);
    }
}

static void make_block(unsigned int block, unsigned int version)
{
    unsigned int i;

    for (i = 0U; i < BLOCK_SIZE; ++i)
        io_block[i] = expected_byte(block, version, i);
}

static int seek_offset(FILE *file, long offset,
    unsigned int iteration, const char *operation);

static int seek_block(FILE *file, unsigned int block,
    unsigned int iteration, const char *operation)
{
    return seek_offset(file, (long)block * BLOCK_SIZE, iteration, operation);
}

static int seek_offset(FILE *file, long offset,
    unsigned int iteration, const char *operation)
{
    ++seek_operations;
    if (fseek(file, offset, SEEK_SET) == 0)
        return 1;
    ++io_errors;
    printf("ERROR: %s seek failed at iteration %u, byte %ld, errno %d.\n",
        operation, iteration, offset, errno);
    fflush(stdout);
    return 0;
}

static int write_block(FILE *file, unsigned int block,
    unsigned int version, unsigned int iteration)
{
    size_t count;

    make_block(block, version);
    if (!seek_block(file, block, iteration, "write"))
        return 0;
    ++write_operations;
    count = fwrite(io_block, 1U, BLOCK_SIZE, file);
    bytes_written += (unsigned long)count;
    if (count != BLOCK_SIZE)
    {
        ++io_errors;
        printf("ERROR: write failed at iteration %u, block %u, "
            "wrote %u of %u bytes, ferror %d, errno %d.\n",
            iteration, block, (unsigned int)count, BLOCK_SIZE,
            ferror(file) != 0, errno);
        fflush(stdout);
        return 0;
    }
    generation[block] = version;
    return 1;
}

static int verify_block(FILE *file, unsigned int block,
    unsigned int iteration, int report_mismatch)
{
    size_t count;
    unsigned int version;
    unsigned int i;
    unsigned long file_offset;

    if (!seek_block(file, block, iteration, "read"))
        return 0;
    ++read_operations;
    count = fread(io_block, 1U, BLOCK_SIZE, file);
    bytes_read += (unsigned long)count;
    if (count != BLOCK_SIZE)
    {
        ++io_errors;
        printf("ERROR: read failed at iteration %u, block %u, "
            "read %u of %u bytes, feof %d, ferror %d, errno %d.\n",
            iteration, block, (unsigned int)count, BLOCK_SIZE,
            feof(file) != 0, ferror(file) != 0, errno);
        fflush(stdout);
        return 0;
    }

    version = generation[block];
    for (i = 0U; i < BLOCK_SIZE; ++i)
    {
        if (io_block[i] != expected_byte(block, version, i))
        {
            file_offset = (unsigned long)block * BLOCK_SIZE + i;
            ++data_errors;
            if (report_mismatch)
                printf("ERROR: signature mismatch at iteration %u, "
                    "byte %lu, block %u, expected %02x, got %02x.\n",
                    iteration, file_offset, block,
                    expected_byte(block, version, i), io_block[i]);
            fflush(stdout);
            return 0;
        }
    }
    return 1;
}

static unsigned char cross_signature_byte(long offset, unsigned int iteration,
    unsigned int byte_index)
{
    unsigned int mixed;

    mixed = ((unsigned int)offset * 11U) +
        iteration * 19U + byte_index * 23U;
    mixed ^= (unsigned int)(offset >> 8) ^ (iteration >> 8);
    return (unsigned char)(mixed ^ 0xC7U);
}

static int verify_cross_write(FILE *file, long offset, unsigned int iteration)
{
    size_t count;
    unsigned int i;
    unsigned char expected;

    if (!seek_offset(file, offset, iteration, "cross-boundary read"))
        return 0;
    ++read_operations;
    count = fread(io_block, 1U, BLOCK_SIZE, file);
    bytes_read += (unsigned long)count;
    if (count != BLOCK_SIZE)
    {
        ++io_errors;
        printf("ERROR: cross-boundary read failed at iteration %u, "
            "byte %ld, read %u of %u bytes.\n",
            iteration, offset, (unsigned int)count, BLOCK_SIZE);
        fflush(stdout);
        return 0;
    }
    for (i = 0U; i < BLOCK_SIZE; ++i)
    {
        expected = cross_signature_byte(offset, iteration, i);
        if (io_block[i] != expected)
        {
            ++data_errors;
            printf("ERROR: cross-boundary signature mismatch at iteration %u, "
                "byte %ld, expected %02x, got %02x.\n",
                iteration, offset + i, expected, io_block[i]);
            fflush(stdout);
            return 0;
        }
    }
    return 1;
}

static int verify_cross_record(FILE *file, unsigned int block,
    unsigned int first, unsigned int end, unsigned int cross_index,
    long cross_offset, unsigned int iteration)
{
    size_t count;
    unsigned int i;
    unsigned char expected;

    if (!seek_block(file, block, iteration, "cross-boundary record read"))
        return 0;
    ++read_operations;
    count = fread(io_block, 1U, BLOCK_SIZE, file);
    bytes_read += (unsigned long)count;
    if (count != BLOCK_SIZE)
    {
        ++io_errors;
        printf("ERROR: cross-boundary record read failed at iteration %u, "
            "block %u, read %u of %u bytes, feof %d, ferror %d, errno %d.\n",
            iteration, block, (unsigned int)count, BLOCK_SIZE,
            feof(file) != 0, ferror(file) != 0, errno);
        fflush(stdout);
        return 0;
    }
    for (i = 0U; i < BLOCK_SIZE; ++i)
    {
        if (i >= first && i < end)
            expected = cross_signature_byte(cross_offset, iteration,
                cross_index + i - first);
        else
            expected = expected_byte(block, generation[block], i);
        if (io_block[i] != expected)
        {
            ++data_errors;
            printf("ERROR: cross-boundary record mismatch at iteration %u, "
                "byte %lu, block %u, expected %02x, got %02x.\n",
                iteration, (unsigned long)block * BLOCK_SIZE + i, block,
                expected, io_block[i]);
            fflush(stdout);
            return 0;
        }
    }
    return 1;
}

static int test_cross_boundary(FILE *file, unsigned int boundary,
    unsigned int iteration)
{
    long boundary_offset;
    long start_offset;
    size_t count;
    unsigned int distance_before;
    unsigned int i;

    boundary_offset = (long)boundary * BLOCK_SIZE;
    distance_before = next_random() % (BLOCK_SIZE - 1U) + 1U;
    start_offset = boundary_offset - distance_before;
    if (!verify_block(file, boundary - 1U, iteration, 1) ||
        !verify_block(file, boundary, iteration, 1))
        return 0;
    for (i = 0U; i < BLOCK_SIZE; ++i)
        io_block[i] = cross_signature_byte(start_offset, iteration, i);

    if (!seek_offset(file, start_offset, iteration, "cross-boundary write"))
        return 0;
    ++write_operations;
    count = fwrite(io_block, 1U, BLOCK_SIZE, file);
    bytes_written += (unsigned long)count;
    if (count != BLOCK_SIZE)
    {
        ++io_errors;
        printf("ERROR: cross-boundary write failed at iteration %u, "
            "byte %ld, wrote %u of %u bytes.\n",
            iteration, start_offset, (unsigned int)count, BLOCK_SIZE);
        fflush(stdout);
        return 0;
    }
    if (!verify_cross_write(file, start_offset, iteration))
        return 0;
    if (!verify_cross_record(file, boundary - 1U,
            BLOCK_SIZE - distance_before, BLOCK_SIZE, 0U,
            start_offset, iteration) ||
        !verify_cross_record(file, boundary, 0U,
            BLOCK_SIZE - distance_before, distance_before,
            start_offset, iteration))
        return 0;

    if (!write_block(file, boundary - 1U, generation[boundary - 1U], iteration) ||
        !write_block(file, boundary, generation[boundary], iteration))
        return 0;
    ++cross_boundary_tests;
    if (!cross_boundary_seen[boundary])
    {
        cross_boundary_seen[boundary] = 1U;
        ++unique_cross_boundaries;
    }
    return 1;
}

static int cancellation_requested(void)
{
    int key;

    if (!kbhit())
        return 0;
    key = getch() & 0xFF;
    if (key == 3)
    {
        stop_reason = 1;
        puts("STOP: Ctrl+C received.");
    }
    else if (key == 27)
    {
        stop_reason = 2;
        puts("STOP: Escape received.");
    }
    else
        return 0;
    fflush(stdout);
    return 1;
}

static int initialize_file(FILE *file)
{
    unsigned int block;

    puts("Creating 120 KiB FSTEST.DAT and writing initial signatures...");
    for (block = 0U; block < BLOCK_COUNT; ++block)
    {
        if (cancellation_requested())
            return 0;
        if (!write_block(file, block, 0U, 0U))
            return 0;
    }
    return 1;
}

static int run_random_test(FILE *file)
{
    unsigned int iteration;
    unsigned int write_block_number;
    unsigned int read_block_number;
    unsigned int boundary;

    puts("Running 10000 random write/read/seek cycles...");
    for (iteration = 1U; iteration <= ITERATIONS; ++iteration)
    {
        if (cancellation_requested())
            return 0;
        write_block_number = next_random() % BLOCK_COUNT;
        if (!verify_block(file, write_block_number, iteration, 1))
            return 0;
        if (!write_block(file, write_block_number, iteration, iteration))
            return 0;
        ++writes_during_test;
        if (!random_write_seen[write_block_number])
        {
            random_write_seen[write_block_number] = 1U;
            ++unique_writes;
        }
        if (!verify_block(file, write_block_number, iteration, 1))
            return 0;
        ++reads_during_test;
        if (!random_read_seen[write_block_number])
        {
            random_read_seen[write_block_number] = 1U;
            ++unique_reads;
        }

        read_block_number = next_random() % BLOCK_COUNT;
        if (!verify_block(file, read_block_number, iteration, 1))
            return 0;
        ++reads_during_test;
        if (!random_read_seen[read_block_number])
        {
            random_read_seen[read_block_number] = 1U;
            ++unique_reads;
        }

        if (iteration <= BLOCK_COUNT - 1U)
            boundary = iteration;
        else
            boundary = next_random() % (BLOCK_COUNT - 1U) + 1U;
        if (!test_cross_boundary(file, boundary, iteration))
            return 0;

        completed_iterations = iteration;
        if (iteration % PROGRESS_INTERVAL == 0U)
        {
            if (!flush_storage(iteration))
                return 0;
            printf("Progress: %u/%u, %u write blocks, %u read blocks, "
                "%u boundaries.\n", iteration, ITERATIONS, unique_writes,
                unique_reads, unique_cross_boundaries);
            fflush(stdout);
        }
    }
    return 1;
}

static int verify_complete_file(FILE *file)
{
    unsigned int block;
    long length;

    puts("Verifying the reopened file...");
    ++seek_operations;
    if (fseek(file, 0L, SEEK_END) != 0 || (length = ftell(file)) < 0L)
    {
        ++io_errors;
        printf("ERROR: could not determine reopened file length, errno %d.\n",
            errno);
        fflush(stdout);
        return 0;
    }
    if (length != (long)FILE_SIZE)
    {
        ++data_errors;
        printf("ERROR: reopened file size is %ld; expected %lu bytes.\n",
            length, FILE_SIZE);
        fflush(stdout);
        return 0;
    }
    for (block = 0U; block < BLOCK_COUNT; ++block)
    {
        if (cancellation_requested())
            return 0;
        if (!verify_block(file, block, ITERATIONS, 1))
            return 0;
    }
    return 1;
}

static void print_summary(int completed)
{
    puts("\nFSTEST summary");
    if (io_errors || data_errors)
        puts("  Status: FAIL");
    else if (stop_reason == 1)
        puts("  Status: stopped by Ctrl+C");
    else if (stop_reason == 2)
        puts("  Status: stopped by Escape");
    else if (completed)
        puts("  Status: PASS");
    else
        puts("  Status: FAIL");
    printf("  File size target: %lu bytes (%u x %u-byte blocks)\n",
        FILE_SIZE, BLOCK_COUNT, BLOCK_SIZE);
    printf("  Completed cycles: %u/%u\n", completed_iterations, ITERATIONS);
    if (seed_initialized)
        printf("  Random seed: %08lx\n", random_seed);
    else
        puts("  Random seed: unavailable");
    printf("  Random writes: %u; paired/random reads: %u\n",
        writes_during_test, reads_during_test);
    printf("  Cross-boundary tests: %u; unique boundaries: %u/%u\n",
        cross_boundary_tests, unique_cross_boundaries, BLOCK_COUNT - 1U);
    printf("  Unique random blocks: %u writes, %u reads of %u\n",
        unique_writes, unique_reads, BLOCK_COUNT);
    printf("  All file operations: %lu seeks, %lu writes, %lu reads\n",
        seek_operations, write_operations, read_operations);
    printf("  Explicit flash flushes: %lu\n", flush_operations);
    printf("  Bytes transferred: %lu written, %lu read\n",
        bytes_written, bytes_read);
    printf("  I/O errors: %u; data errors: %u\n", io_errors, data_errors);
    if (test_file_removed)
        puts("  FSTEST.DAT: deleted");
    else if (test_file_created)
        puts("  FSTEST.DAT: retained for inspection");
    else
        puts("  FSTEST.DAT: not created");
    fflush(stdout);
}

static int test_file_available(void)
{
    FILE *existing;

    errno = 0;
    existing = fopen(FILE_NAME, "rb");
    if (existing != NULL)
    {
        if (fclose(existing) != 0)
            printf("ERROR: could not close existing %s, errno %d.\n",
                FILE_NAME, errno);
        ++io_errors;
        printf("ERROR: %s already exists; it will not be overwritten.\n",
            FILE_NAME);
        fflush(stdout);
        return 0;
    }
    if (errno != ENOENT)
    {
        ++io_errors;
        printf("ERROR: could not check %s, errno %d.\n", FILE_NAME, errno);
        fflush(stdout);
        return 0;
    }
    return 1;
}

int main(void)
{
    FILE *file;
    int completed;
    int close_failed;
    int cleanup_failed;

    puts("CAUTION, USE THIS APP SPARINGLY AS IT GENERATES LOTS OF FLASH WRITES AND WILL WEAR OUT THE PICO STORAGE");
    puts("FSTEST - 120 KiB random CP/M file-system integrity test");
    puts("Press Ctrl+C or Escape to stop and print a summary.");
    if (!initialize_random_seed())
    {
        print_summary(0);
        return 1;
    }
    if (!test_file_available())
    {
        print_summary(0);
        return 1;
    }

    file = fopen(FILE_NAME, "wb+");
    if (file == NULL)
    {
        ++io_errors;
        printf("ERROR: could not create %s, errno %d.\n", FILE_NAME, errno);
        print_summary(0);
        return 1;
    }
    test_file_created = 1;

    completed = initialize_file(file) && run_random_test(file);
    close_failed = fclose(file) != 0;
    if (close_failed)
    {
        ++io_errors;
        printf("ERROR: close failed for %s, errno %d.\n", FILE_NAME, errno);
    }
    if (completed && !close_failed)
    {
        completed = flush_storage(completed_iterations);
        if (completed)
        {
            file = fopen(FILE_NAME, "rb");
            if (file == NULL)
            {
                ++io_errors;
                printf("ERROR: could not reopen %s, errno %d.\n",
                    FILE_NAME, errno);
                completed = 0;
            }
            else
            {
                completed = verify_complete_file(file);
                if (fclose(file) != 0)
                {
                    ++io_errors;
                    close_failed = 1;
                    printf("ERROR: close failed for %s, errno %d.\n",
                        FILE_NAME, errno);
                }
            }
        }
    }
    cleanup_failed = 0;
    if (!close_failed && !io_errors && !data_errors &&
        (completed || stop_reason))
    {
        cleanup_failed = remove(FILE_NAME) != 0;
        test_file_removed = !cleanup_failed;
        if (cleanup_failed)
        {
            ++io_errors;
            printf("ERROR: could not delete %s, errno %d.\n",
                FILE_NAME, errno);
        }
    }
    print_summary(completed);
    return completed && !close_failed && !cleanup_failed ? 0 : 1;
}
