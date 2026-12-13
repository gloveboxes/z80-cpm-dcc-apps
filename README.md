# Build Apps for CP/M drives A–D

Initialize submodules in the project checkout and stop the emulator before
updating its disks. Run the shared builder from the project root:

```sh
# ESP32 Altair
python3 Apps/build-cpm-app-disks.py -d disks/512kb

# Z80 ROMless SBC
python3 Apps/build-cpm-app-disks.py -d src/disks/native
```

On Windows, use `py -3` in place of `python3`. The required `-d` option names
the folder containing the existing 512 KiB images. Append `--drive C` (for
example) to build that drive's apps and shared apps and update only that image.
Each project updates its own disks.

The folder containing an application controls where it is installed:

| Folder | Destination image |
| --- | --- |
| `disk-a-apps` | A: `drive_a_cpm63k.img` |
| `disk-b-apps` | B: `drive_b_bdsc.img` |
| `disk-c-apps` | C: `drive_c_escape.img` |
| `disk-d-apps` | D: `drive_d_blank.img` |
| `disk-all-apps` | All four images above |

Applications can sit directly in a disk folder or in nested application
subfolders. Other folders, including `disk-ignore`, `DATE`, `COMMON`, `GAMES`
and `UTILITIES`, are not scanned for applications. Nested tests and fixtures
are excluded, as are generated sources and build directories.

- C applications are built with dcc using their `dccmake.txt`, preserving
  multi-source configurations and output names. ISAM builds ISAM.LIB in bank 1
  and the DOCTOR/DOCGEN clients in bank 0. In directories without a
  configuration, each `.c` file is built with dccmake defaults.
- Fixed-address libraries use `dcc-output-format=lib` and the native `l80c`
  library linker.
- A composite application has a root `dccmake.txt` containing
  `dcc-projects=lib,host`. It is discovered once; its children are not also
  scheduled as standalone applications. One root `dccmake` builds children
  in the declared order, generating the typed contract/wrappers before the
  host build. Both outputs are collected before either is installed.
  Standalone library jobs also precede standalone C hosts.
- `.asm` applications are assembled and linked with M80/L80 through `ntvcm`.
  Sources marked `; altair-z80 standalone` (including LS) use native
  `m80c`/`l80c` and supply their own startup and helpers.
  When C and assembly implementations produce the same executable, the C build
  takes precedence (currently MCPDONE and SHEETS).
- `.bas` applications are copied as source files with CRLF line endings and
  a CP/M Ctrl-Z end marker so MBASIC can load them. Repository sources retain
  their original line endings.

Builds run in a temporary workspace. The installer validates all four
filesystems before publishing and preserves unrelated files and system tracks.

Use `--list-only` to preview jobs, `--assembly-only` to build only assembly
apps, and `--dcc-directory` or `--ntvcm` to select tools. `--library-linker`
overrides the library linker and defaults to `DCC_L80CC` when set.

The builder needs Python 3.9+, DCC with `M80.COM` and `L80.COM`, and `ntvcm`.
Put the tools on `PATH` or set `DCC_DIR` and `NTVCM_DIR`. Disk installation
uses the parent project's `external/z80-cpm-container` submodule and either
host `cpmtools` or Apple Container on macOS.
