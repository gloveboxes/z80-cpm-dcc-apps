# Banked memory with DXSVC

[DXSVC.C](DXSVC.C) and [DXSVC.H](DXSVC.H) include the C support for the CP/M
banked BIOS ABI 1.0, call revision 1. Banked memory is part of the platform, so
no call needs initialization or a capability check. Build applications and
libraries against it and deploy matching firmware, boot package and drive A
system records together.

| Prefix | Responsibility |
| --- | --- |
| `lib_*` | Load and unload typed bank-1 libraries, enumerate exports, validate signatures and transfer bounded call frames |
| `bnk_*` | Allocate and free shared-pool memory with checked byte transfers |
| `bio_*` | Raw BIOS adapter from the dcc calling convention to the public register ABI |

`LIB_*` constants are library errors; `BIO_*` constants are BIOS statuses,
addresses and pool geometry. Prefer `bnk_*` over `bio_*` for buffers you allocate.

## Use from an application

```c
#include "DXSVC.H"
```

```ini
dcc-input=APP.C, ../../COMMON/DXSVC.C
dcc-include-directory=${DCC_DIR}, ../../COMMON
```

This is the same configuration as every other DXSVC client. The linker keeps
only the routines an application reaches.

A host for a typed library also compiles the `B1HOST.C` that dccmake generates;
see [LIBDEMO](../disk-b-apps/LIBDEMO/README.md). Generated wrappers include
[BANKLIB.H](BANKLIB.H), which maps the names dccmake emits to DXSVC. Do not
include it from applications.

A bank-1 library includes `DXSVC.H` for `LIB_TOKEN_ADDRESS` and pool geometry,
but does not compile `DXSVC.C`. Calls are synchronous, and bank-1 code must not
re-enter the bank-switch gateway.

Bank-memory handles are bank offsets, never local C pointers. Objects exposed by
typed libraries use their own opaque handles. Do not mix the two kinds.

`lib_check()` returns nonzero while the library is open and its pool epoch is
current; otherwise it returns 0 with `LIB_ARGUMENT` (not open) or `LIB_STALE`. A
client that holds its own `bnk_*` lease from the same pool calls it before
*writing* to the lease, since the epoch proves the address still belongs to this
owner. Reads need no separate check when a library call that validates the epoch
follows them.

## Contracts and errors

- Library open/close, export-name/signature queries and raw calls return 1
  on success, zero on failure. Check
  `lib_last_error()` for the `LIB_*` reason and check the exported
  function's result separately. A failed load attempt invalidates the newly
  loaded module; if that cleanup fails, `LIB_CLEANUP` takes precedence.
  Trying to open another library while one is already open instead returns
  `LIB_ARGUMENT` and preserves the current module.
- Export-name buffers need at least nine bytes. Signature buffers have an
  explicit capacity, at most 256 bytes. Raw call bodies are at most 256 bytes;
  prefer the generated typed wrappers over constructing frames manually.
- Applications do not inspect private resident signatures or tables.
  `bio_query()` discovers pool geometry, byte-copy entries and the
  structured library service. `bio_control_library()` submits its
  versioned 32-byte request without exposing loader-private mailboxes and
  reads the response back. `bio_invoke_library()` submits a CALL, whose
  status returns from the gateway and whose results return in the call frame,
  without reading the record back.
  Memory and library APIs can be used in either order; opening a library does
  not reset the pool.
- Memory operations return zero on failure; allocation returns a nonzero
  handle, while size/available report bytes. `bnk_free(0)` succeeds.
  `bnk_reset()` is destructive to every allocation in the shared pool.
  Reset the pool only with it or `bio_reset()`: both advance
  `bio_pool_resets`, which pool owners in bank 0 compare to detect a
  recycled extent. A raw gateway RESET is not counted and is unsupported.
  `bnk_last_error()` reports a `BIO_*` status, including argument,
  invalid-handle, pinned-release and out-of-memory errors. Raw BIOS wrappers
  expose `bio_last_error()` independently of a function's ordinary result;
  a successful function returning zero is not a BIOS error.
- A failed `onload` hook must release resources it acquired before returning.
  The host invalidates the module but does not invoke `onunload` after a
  partially completed `onload`.

## Call ownership and bounded work

Byte-granular BIOS transfers validate the entire range before copying.
Counts divisible by 16 jump directly to the raw multi-burst path, without
constructing a tail-buffer stack frame. Other counts use stack-local storage to preserve
surrounding bytes, including requests ending at `FF00h`. No C scratch-tail
implementation or shared static transfer buffer is needed.

Checked memory reads/writes share one assembly adapter for DCC's four-argument
stack ABI, avoiding nested C transfer frames. They still call
`bnk_size()` for every operation: no cached allocation bounds can survive
free or reset. Offset and length are checked without unsigned wrap before either
memory range is touched. The raw gateway keeps its low count and direction in A,
updates its group count once per 256 bytes, and saves the advancing source SP in
the source bank instead of recomputing its address every burst. It still selects
banks exactly twice per 16 bytes, preserves IX/IY/SP/IFF and occupies 237 bytes.
The payload instructions preserve the main carry flag, so the loop reuses it
for destination-bank dispatch rather than testing direction again.
See [MEMPERF](../disk-b-apps/MEMPERF/README.md#reproducible-cpu-cycle-measurements) for measured
CPU-cycle savings; hardware throughput requires running the rebuilt benchmark.

Opening reserves one 512-byte pool extent (a 272-byte request rounded to the
allocation unit). It stages the FCB, then reuses that extent for every call.
Steady-state calls perform **no allocation or free**; close and failed open
release it. Failed calls retain it for retry or close and do not publish outputs.
Frame setup clears alignment padding, not the copied body.

Generated typed wrappers use a four-byte `lib_binding_t` per function.
They compare the complete canonical signature once per module generation, then
reuse its export index. Native counters verify twenty consecutive bound calls
perform zero additional signature reads, library queries, allocations or frees;
reload forces rebinding. Raw `lib_call()` still compares the full signature each time.
Do not reuse one binding for different name/signature pairs or mutate loaded
metadata through raw writes. No hardware latency improvement is claimed.

Before writing a reused frame, the runtime compares `bio_pool_resets`
with the value recorded at open, so a steady-state call enters bank 1 once: the
frame and the CALL record out, one request and the frame back. Resident
dispatch validates module generation and pool epoch. Invalidation/reload makes
old bindings stale;
pool RESET makes old frame ownership stale. After a reset the runtime never
writes or frees the old frame, because another owner may now hold the same
address. `LIB_STALE` reports this explicitly; close and reopen to recover.

Host and library DMA/search continuations are separate. Search Next reloads the
shared directory sector before resuming, so interleaved searches across drives
work correctly. This adds a directory read to resumed searches. Current drive,
current user and allocation state remain shared, just as ordinary CP/M calls do.
Private context snapshots pack the DMA word and only the seven actual search
bytes; shared disk-geometry scratch is neither saved nor restored. The host BDOS
proxy uses the same search packing as library entry/return. Resident metadata
selectors use flag-preserving bit operations instead of saving AF on the stack,
and SIZE validates live table entries directly without caching their values.
Before every CCP-launched `.COM`, CP/M starts a fresh banked runtime: it
reclaims all 5,632 pool bytes, invalidates the previous library, clears its
DMA/search context and starts a new module-generation/pool-epoch namespace.
This happens whether the previous app returned with `RET`, warm-booted or
left allocations open. No pool allocation or library handle survives into
the next app. Repeated SUBMIT jobs therefore do not accumulate allocations,
fragmentation or generation exhaustion across app launches.

Module generations, pool epochs and per-call object tokens never wrap within
one application's lifetime. Explicit `bnk_reset()` still advances
the epoch and invalidates pool leases without unloading the current library.
LOAD/RESET and calls still report exhaustion rather than reusing tokens
inside an app. CP/M's application-start service (E=10) is for the CCP, not
for SDK initialization or recovery during a live session. A program that
chains another image without returning to the CCP owns its cleanup.
