# CHECKERS (dcc / CP/M 2.2)

Human (White) versus CPU (Black) American checkers, with a colourful
80-column by 30-row VT100/ANSI display. The board uses 6-column by 3-row
squares with centered pieces and a stats panel alongside. ASCII pieces are
drawn as white or black chips,
so the game never relies on telling colours apart: `M`/`m` are men, `K`/`k`
are kings, White uppercase and Black lowercase. Jumps are compulsory and a
multi-jump chain is played as one move, so the board state changes exactly
once per turn. The side panel shows how many pieces you and the CPU have taken.

## Controls

| Key | Action |
| --- | --- |
| Arrows, or Ctrl-E/X/S/D | Move the magenta cursor up/down/left/right |
| Space or Enter | Select a White piece, then each highlighted landing square |
| T | Calculate a tip; cyan squares mark the source and first landing |
| 1 / 2 / 3 | Fast / Standard / Hard (4 / 5 / 6 plies); Fast is the default |
| N | Start a new game, retaining difficulty and win/loss/draw totals |
| Escape | Cancel a selection; otherwise ask to save and quit |
| Q or Ctrl-C | Ask to save and quit |

### Saving and resuming

Quitting asks **Y** save & quit, **N** quit without saving, or **Escape**
resume play. **Y** writes `CHECKERS.SAV` on the current drive: the board, side
to move, halfmove clock, repetition history, difficulty, win/loss/draw totals
and last move. The next time `CHECKERS` starts from that drive it restores the
game automatically. **N** deletes any earlier `CHECKERS.SAV`, so the next run
starts a new game. A save file that fails validation (wrong signature,
impossible position, or history that does not match the board) is ignored and
a new game starts. The file is written with CP/M BDOS sequential-record calls
rather than stdio, which would add about 6 KB of runtime to the program.

During CPU and tip searches, the Nodes count in the side panel updates every
250 nodes. A 1000 Hz, 50 ms speaker pip signals that the search has finished. The
timer and cancellation keys are checked every 50 search nodes. The game runs
silently when the speaker is unavailable.

The CPU and tips use the same iterative-deepening alpha-beta **minimax**
engine over the same move generator, and evaluates tips at the current level. Evaluation is material (man 100, king 170)
plus placement: men advance toward the crowning rank and favour central
squares, kings favour the centre. Make/unmake update the evaluation
incrementally, captures extend the search below the root, killer moves order
quiet cutoff moves, and a 14-ply guard bounds every line. A search is capped
at 40,000 nodes; if the cap is reached it uses the last fully completed depth,
so Hard can fall back to five plies in busy positions. This is a small Z80
engine, not tournament strength.

The CPU's answer to White's first move comes from a small built-in table, and
a tip before that move is a random one of the seven openings. Both appear at once at every
level (the panel shows search depth 0). All later moves and tips are searched.

A capture chain is entered one landing at a time; the board changes when the
chain is complete. This also allows a king to return to its starting square.
A tip marks its source and first landing in cyan and shows its final square
in the panel, but never moves anything. Q,
Ctrl-C and a lone Escape stop either search with the simulated position
restored, then show the save-and-quit prompt; choosing Escape there resumes
(the CPU restarts its search). Other input during thinking is ignored. ANSI
CSI and SS3 arrows are supported; a 120 ms shared-service timer distinguishes
lone Escape. Fast is recommended on slow emulators or hardware.

## Rules

American checkers: men move and jump one diagonal square forward, kings move
and jump in all four diagonal directions. Jumps are compulsory and any
available jump may be chosen; a chain is played to its end as one move, and a
man that reaches the crowning rank mid-chain is crowned and the chain stops.
The game is won by capturing every opposing piece or by leaving the opponent
with no legal move.

The game draws at threefold repetition or after 80 halfmoves (40 moves)
without a capture or a crown, whichever happens first; a loss has priority
over a draw on the same turn. Repetition uses exact packed positions, not
collision-prone hashes, including positions along the current search line.
A capture or crown resets the repetition history.

## Build and run

Set `DCC_DIR` and `NTVCM_DIR` to the local compiler/emulator directories and put
their tools on `PATH`. From this directory:

```sh
dccmake
ntvcm -n -c build/CHECKERS.COM
```

This creates `build/CHECKERS.COM` without writing a disk image. Generated `.COM`
files are ignored by Git; rebuild after a fresh checkout.

```powershell
./build-app.ps1 -BuildOnly
```

This collects the executable into this directory without installing it.
The repository's `Apps/build-cpm-app-disks.py` discovers this application
automatically from its `dccmake.txt`. At the CP/M prompt, switch to C: and
run `CHECKERS`.

Input is nonblocking BDOS 6; rendering uses a game-local 2 KB unsigned-byte
buffer drained through BIOS `CONOUT`, following
[raw console guidance](../../COMMON/RAW-CONSOLE.md). Output does not swallow
arrow keys or trigger Ctrl-S flow control. Board updates redraw only squares
whose glyph or background changed. [DXSVC](../../COMMON/DXSVC.H)
provides the shared Escape timer and speaker sound API.

The engine scores incrementally and uses `static inline` helpers. The board
array has a border of off-board cells, so a step off the edge reads a marker
instead of needing a bounds test, and a cheap jump test skips the capture walk
for pieces that cannot capture. Repetition keys are stored only from the fourth
ply, the first at which a position can recur. Save files hold zero for the
off-board cells. All move lists, history and console storage are static and
bounded. The build reserves
a 4 KB stack. Scalar indexing and `memcpy` move transfers deliberately avoid
dcc miscompilations of nested member/index expressions and aggregate
array-to-local assignments observed while testing the real Z80 executable.

## Tests

From the repository root:

```sh
node Apps/disk-c-apps/CHECKERS/tests/regression.mjs \
  /tmp/checkers-tests /path/to/dcc /path/to/ntvcm
```

The runner uses an isolated directory and never installs into disk images.
It runs:

- Sanitized native rule/search and UI/raw-console tests.
- Standard perft positions (initial position to depth 7: 179,740 leaf nodes,
  cross-checked against two independent host models), compulsory-jump,
  multi-jump chain, both sides' crowning, king loops and king-direction
  fixtures.
- Independent unpruned minimax score and chosen-move comparisons,
  incremental-evaluation consistency checks, repetition and draw-clock
  behaviour, and save/restore state restoration.
- The dcc-compiled rule/search tests under CP/M in `ntvcm`.
- The full UI under a mock CP/M console: cursor and colour rendering, buffer
  boundaries, every byte value, drawing-time input, arrows and Escape
  timeout, human/CPU turns, non-mutating tips, crowning through the UI,
  the live node counter, quit-during-search, and save prompt,
  round trip, write-failure handling and corrupt-file rejection against an
  in-memory CP/M file.
- A complete `ntvcm` startup, save, restore and discard of `CHECKERS.SAV`,
  and a CP/M memory-budget check.
