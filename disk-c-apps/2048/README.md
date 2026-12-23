# 2048 (dcc C11)

`2048.C` is a 4x4 slide-and-merge game for CP/M 2.2 on the Z80. Tiles are
stored as exponents (value `1 << exponent`), so slides and merges are
single-pass operations with no temporary board copy. The game continues past
2048 and supports undo.

## Controls

- Arrow keys, `HJKL`, or `WASD` slide the board.
- `U` undoes the last move (64-move history).
- `R` restarts; `?` shows help; `Q` quits.
- Lone `Escape` (after a 120 ms timer) quits; `Escape` plus `A/B/C/D`
  is an arrow-key sequence.

## Display and performance

Tiles are rendered as coloured numeric cells in a nonblocking raw-console
buffer drained with `bios(4, byte)` (BDOS function 6 input, `0xff`).
Only cells whose exponent changed are redrawn, so a move costs one
incremental update plus one spawn. Sound is minimal: a merge tone, a
fanfare on reaching 2048, and game-over / cancel / confirm presets,
guarded by `snd_init()`.

## Services

Random tile placement uses `svc_random_u16()` and the Escape timer uses
timer 0 from `../../COMMON/DXSVC.C`. The host must provide ROMLESS-SVC/1
on ports 2/3/4; plain `ntvcm` has no service backend, so live play is
verified on the Apple container or hardware, not under bare `ntvcm`.
The best score is stored in `2048.BST` (magic header plus little-endian
32-bit score) using BDOS file functions.

## Build

```sh
export DCC_DIR=$HOME/GitHub/dcc
export NTVCM_DIR=$HOME/GitHub/ntvcm
dccmake          # creates build/2048.COM
```

## Tests

```sh
node tests/regression.mjs /tmp/2048-regression "$DCC_DIR" "$NTVCM_DIR"
```

The regression builds the `.COM`, checks that code, static storage and the
1024-byte stack fit CP/M memory, and runs `tests/test_2048.c` against the
real game source with mocked BDOS/BIOS/DXSVC/sound: slide and merge
rules in all directions, spawn, undo, input handling, best-score file
handling, buffer bounds and sound.
