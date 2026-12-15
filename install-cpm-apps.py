#!/usr/bin/env python3
"""Install built apps into native CP/M disk images."""

import argparse
from contextlib import ExitStack
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

APPS = Path(__file__).resolve().parent
CONTAINER = Path(os.environ.get(
    "Z80_CPM_CONTAINER", APPS.parent / "external/z80-cpm-container"
)).expanduser().resolve()
CPM = CONTAINER / "sbc/src/cpm"
if not (CPM / "build_images.py").is_file():
    raise SystemExit("Initialize z80-cpm-container with git submodule update --init --recursive "
                     "or set Z80_CPM_CONTAINER.")

sys.path.insert(0, str(CPM))
import build_images

IMAGE = "z80-cpm:local"
DRIVES = ("A", "B", "C", "D")


def contents(file: Path) -> bytes:
    data = file.read_bytes()
    if file.suffix != ".BAS":
        return data
    text = data.decode("utf-8").rstrip("\x1a")
    text = re.sub(r"\r\n|\r|\n", "\r\n", text)
    if text and not text.endswith("\r\n"):
        text += "\r\n"
    return (text + "\x1a").encode("utf-8")


def install(workspace: Path, drives: str) -> None:
    paths = {name: workspace / "images" / f"{name}.img" for name in drives}
    source = {path.name: path.read_bytes() for path in paths.values()}
    build_images.validate_disk_filesystems(source)
    result = {}
    cpmcp = shutil.which("cpmcp")
    for name, path in paths.items():
        files = {}
        for app in sorted((workspace / "files" / name).iterdir()):
            if not re.fullmatch(r"[A-Z0-9_]{1,8}\.(COM|LIB|BAS)", app.name):
                raise ValueError(f"invalid CP/M app name: {app.name}")
            files[app.name] = contents(app)
        disk = source[path.name]
        updated = build_images.install_files(disk, files, (), cpmcp) if files else disk
        if updated[:build_images.SYSTEM_BYTES] != disk[:build_images.SYSTEM_BYTES]:
            raise ValueError(f"installation changed the system tracks of drive {name}")
        result[path.name] = updated
    build_images.validate_disk_filesystems(result)
    for path in paths.values():
        path.write_bytes(result[path.name])


def build_disks(workspace: Path, destinations: list[Path], drives: str,
                worker=None) -> None:
    originals = [path.read_bytes() for path in destinations]
    for path, original in zip(destinations, originals):
        if len(original) != build_images.DISK_IMAGE_BYTES:
            raise ValueError(f"expected a 512 KiB disk image: {path}")
    images = workspace / "images"
    images.mkdir()
    staged = [images / f"{name}.img" for name in drives]
    for path, original in zip(staged, originals):
        path.write_bytes(original)

    if worker is not None:
        worker(workspace)
    elif all(shutil.which(tool) for tool in ("cpmcp", "cpmrm", "fsck.cpm")):
        install(workspace, drives)
    elif sys.platform == "darwin" and shutil.which("container"):
        if any("," in str(path) for path in (APPS, CONTAINER, workspace)):
            raise ValueError("Apple Container mount paths cannot contain commas")
        if subprocess.run(["container", "image", "inspect", IMAGE],
                          capture_output=True).returncode:
            subprocess.run(["container", "build", "-f", "docker/Dockerfile", "-t", IMAGE, "."],
                           cwd=CONTAINER, check=True)
        subprocess.run([
            "container", "run", "--rm",
            "--mount", f"type=bind,source={APPS},target=/apps,readonly",
            "--mount", f"type=bind,source={CONTAINER},target=/toolchain,readonly",
            "--mount", f"type=bind,source={workspace},target=/build",
            "--env", "Z80_CPM_CONTAINER=/toolchain",
            "--entrypoint", "python3", IMAGE,
            "/apps/install-cpm-apps.py", "/build", "--worker",
        ], check=True)
    else:
        raise ValueError("install cpmtools (cpmcp, cpmrm and fsck.cpm), or use Apple Container on macOS")

    # Prepare every replacement on its destination filesystem before publishing.
    with ExitStack() as stack:
        replacements = []
        for name, destination, path, original in zip(drives, destinations, staged, originals):
            if destination.read_bytes() != original:
                raise ValueError(f"drive {name} changed during the build: {destination}")
            updated = path.read_bytes()
            if updated == original:
                continue
            directory = Path(stack.enter_context(tempfile.TemporaryDirectory(
                prefix=".cpm-apps-", dir=destination.parent)))
            replacement = directory / destination.name
            replacement.write_bytes(updated)
            shutil.copymode(destination, replacement)
            replacements.append((name, replacement, destination))
        for name, replacement, destination in replacements:
            os.replace(replacement, destination)
            print(f"Updated drive {name}: {destination}", flush=True)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("workspace", type=Path)
    parser.add_argument("disks", type=Path, nargs="*")
    parser.add_argument("--worker", action="store_true", help=argparse.SUPPRESS)
    args = parser.parse_args()
    try:
        workspace = args.workspace.resolve(strict=True)
        # The builder creates one artifact directory per selected drive.
        folders = sorted((workspace / "files").iterdir())
        if not folders or any(folder.name not in DRIVES or not folder.is_dir()
                              for folder in folders):
            raise ValueError("expected app directories named A, B, C or D")
        drives = "".join(folder.name for folder in folders)
        if args.worker:
            install(workspace, drives)
            return
        disks = [path.resolve(strict=True) for path in args.disks]
        if len(disks) != len(drives) or len(set(disks)) != len(drives):
            parser.error(f"expected one distinct disk image per drive: {', '.join(drives)}")
        build_disks(workspace, disks, drives)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        parser.exit(1, f"CP/M app installation failed: {error}\n")


if __name__ == "__main__":
    main()
