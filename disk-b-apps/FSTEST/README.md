# FSTEST: CP/M file-system integrity test

`FSTEST.COM` is a DCC C application for the B: CP/M drive. It creates a
120 KiB `FSTEST.DAT` file, performs 10,000 random update cycles, and verifies
the file contents with identifiable byte signatures.

## Build

From this directory, with `DCC_DIR` set to the local DCC toolchain:

```sh
dccmake
```

The output is `build/FSTEST.COM`. The shared disk builder also discovers this
application and installs it on B:.

## Run

Switch to B: before running the test so `FSTEST.DAT` is created on that drive:

```text
B:
FSTEST
```

The test uses the current CP/M drive, not necessarily the drive containing
`FSTEST.COM`. It refuses to overwrite an existing `FSTEST.DAT`; preserve or
remove that file before starting.

The Pico utility service must be available. FSTEST requests two 16-bit random
values through `DXSVC.C` and combines them into a 32-bit seed. The seed drives
the local pseudorandom sequence used for block selection. The program reports
the seed so a run can be identified, and exits without testing if the random
service is unavailable.

## Test sequence

1. Check that `FSTEST.DAT` does not exist, then create it in binary update
   mode (`wb+`).
2. Write 960 records of 128 bytes, covering 122,880 bytes.
3. Run 10,000 random cycles. Each cycle:
   - selects a random block;
   - checks its current signature before overwriting it;
   - seeks to the block;
   - writes a new generation-specific signature;
   - seeks back and immediately verifies the write;
   - selects and verifies a second random block;
   - cycles through every boundary between two 128-byte records, then selects
     random boundaries for the remaining cycles;
   - checks both complete records before the cross-boundary write;
   - writes 128 bytes from an unaligned offset so the transfer crosses that
     boundary;
   - immediately reads and verifies the 128-byte cross-boundary transfer;
   - verifies both complete records, including the bytes outside the transfer;
   - restores both affected records to their current verified generations.
4. Close the file, flush the disk backend, reopen the file, check its length,
   and read and verify every block.

Every transfer uses binary `fread` and `fwrite` operations; no text conversion
or line-oriented I/O is involved. The block format contains the `FST1` marker,
the block number, the write generation, and a deterministic byte signature.
This catches altered, missing, stale and incorrectly positioned data. CP/M
stores the file in 128-byte records, so each test block maps directly to one
logical CP/M record and exercises seeks, directory updates, flash writes and
read caching across the entire file.

Progress is printed every 500 cycles. Seek, short-read and short-write errors
are printed immediately. Signature mismatches report the iteration, absolute
byte offset, block, expected byte and received byte.

Press Ctrl+C or Escape to stop. FSTEST closes the file, deletes `FSTEST.DAT`,
and prints a summary containing:

- completed cycles;
- the random seed;
- write and read counts;
- unique randomly accessed blocks;
- unique cross-record boundaries;
- explicit flash flushes;
- seek, write and read operation totals;
- bytes transferred;
- I/O and data error totals;
- whether `FSTEST.DAT` was deleted;
- PASS, FAIL or stopped status.

The random read count covers the immediate write checks and separately chosen
random reads. The total read count also includes the pre-write, boundary and
final verification reads.

The test file is also deleted after a successful run. It is retained when the
test fails so its contents can be inspected.

## Cache and flash coverage

An immediate reread primarily tests the CP/M/DCC path and the Pico's two-block
4 KiB write cache; it does not by itself prove that the data reached flash.
After every 500 cycles, FSTEST sends the disk backend's explicit flush command.
The backend writes any dirty 4 KiB sector through the journal, verifies the
programmed flash bytes, and returns an error if commit or verification fails.
This turns cache-resident test writes into checked flash writes throughout the
run rather than delaying every write until completion.

FSTEST closes the file and performs another mandatory flush before reopening
and verifying the complete logical file. A matching sector may still be served
from the now-clean backend cache. This does not test a cold read, power-cycle
persistence, or journal recovery after an interrupted write; the flash backend
itself compares programmed bytes with the cache during a commit.

## Host regression tests

From this directory, after building the application:

```sh
cc -std=c99 -D_POSIX_C_SOURCE=200809L -D_DARWIN_C_SOURCE \
  -Wall -Wextra -Werror tests/fstest_test.c -o build/fstest_test
build/fstest_test
```

The tests use a temporary directory and inject boundary corruption and cleanup
failure. The expected error messages are part of the test output.
