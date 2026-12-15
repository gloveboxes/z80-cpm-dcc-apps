# SOUND: speaker engine tour

A self-checking tour of the port `0x15` speaker through the `snd_*` API in
[DXSVC](https://github.com/gloveboxes/esp32-altair-8800/tree/main/Apps/COMMON).
It plays all ten effect primitives (including a do-re-mi note sequence), all
63 presets, scaled playback, and the priority, queue, live-update, clear and
stop feedback paths. Each request's status result is checked; the summary
reports engine completed/rejected counts and check failures. Any key stops.

Run `SOUND HELP` to see the options or `SOUND LIST` to see all 63 preset
numbers and sound names. Run `SOUND P=1` to play the coin preset, or run
`SOUND` with no arguments for the full tour.

By default, preset playback returns to CP/M as soon as the speaker accepts
the request, just as with `W=0` or `W=FALSE`. A repeating preset continues
until stopped or replaced. Use `SOUND P=1 W=1` or `W=TRUE` to wait.

Use `SOUND P=4 D=3000` to play the repeating engine preset for up to three
seconds. `D=` accepts 1 through 65,535 milliseconds and waits until the preset
finishes or the limit expires. It can be used with `W=1` or with `W=` omitted.

Play a fixed-frequency tone by giving its frequency in hertz and duration in
milliseconds. Both values accept 1 through 65,535. For example:

```text
SOUND F=440 D=1000
SOUND F=2000 D=250 W=1
```

The first command returns after the tone is accepted; the second waits for it
to finish. `W=0` and `W=FALSE` also return immediately; `W=TRUE` waits.
The sound engine does not provide software volume or duty-cycle control.
Adjust the speaker circuit's volume potentiometer where fitted.

Build from this folder:

```sh
DCC_DIR=/path/to/dcc /path/to/dcc/dccmake
```

The shared DXSVC sources are in `Apps/COMMON`. The Apps build installs
`SOUND.COM` on drive C. Run `C:SOUND` in the host emulator to hear it through the computer's
speakers, or on Stage 10 with the
[ATtiny85 speaker wired to the OLED bus](../../../docs/docs/en/implementation/phase-10-websocket.md#attiny85-speaker).
