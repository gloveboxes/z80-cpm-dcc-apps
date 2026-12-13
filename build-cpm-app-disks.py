#!/usr/bin/env python3
"""Build Apps and install their artifacts into native CP/M disk images."""
import argparse
from dataclasses import dataclass, field
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import time

APPS = Path(__file__).resolve().parent
ROOT = APPS.parent
EXCLUDED = re.compile(r'^(build(?:-.+)?|generated|tests?|fixtures?|banksdk)$', re.I)
NAME = re.compile(r'^[A-Z0-9_]{1,8}\.(COM|LIB|BAS)$')

@dataclass
class Job:
    kind: str
    directory: Path
    source: Path
    output: str
    targets: str
    arguments: list = field(default_factory=list)
    members: list = field(default_factory=list)


def settings(path):
    result = {}
    for line in path.read_text().splitlines():
        line = line.split('#', 1)[0].strip()
        if line:
            if '=' not in line:
                raise ValueError(f'Expected key=value in {path}: {line}')
            key, value = line.split('=', 1)
            result[key.strip().lower()] = value.strip()
    return result


def output_job(directory, targets, config):
    data = settings(config)
    value = data.get('dcc-output')
    if not value:
        raise ValueError(f'dcc-output is missing in {config}')
    fmt = data.get('dcc-output-format', 'com').lower()
    if fmt not in ('com', 'lib'):
        raise ValueError(f'Invalid dcc-output-format in {config}: {fmt}')
    output = re.sub(r'\.(COM|LIB)$', '', value, flags=re.I).upper() + '.' + fmt.upper()
    return Job('library' if fmt == 'lib' else 'dcc', directory, config, output, targets)


def members(directory, targets, ancestors=()):
    directory = directory.resolve(strict=True)
    if directory in ancestors or len(ancestors) > 16:
        raise ValueError(f'Composite project cycle or excessive nesting at {directory}')
    config = directory / 'dccmake.txt'
    data = settings(config)
    if 'dcc-projects' not in data:
        return [output_job(directory, targets, config)]
    projects = [s.strip() for s in data['dcc-projects'].split(',') if s.strip()]
    if not projects:
        raise ValueError(f'dcc-projects is empty in {config}')
    result = []
    for project in projects:
        def expand(match):
            value = os.environ.get(match[1])
            if not value:
                raise ValueError(f'Project environment variable is not set: {match[1]}')
            return value
        project = re.sub(r'\$\{([A-Za-z_][A-Za-z0-9_]*)\}', expand, project)
        result.extend(members(directory / project, targets, (*ancestors, directory)))
    return result


def discover(apps, assembly_only=False, drives='ABCD'):
    jobs = []
    for bucket in ('all', *drives.lower()):
        root = apps / f'disk-{bucket}-apps'
        if not root.is_dir():
            raise ValueError(f'Application folder not found: {root}')
        targets = drives if bucket == 'all' else bucket.upper()
        for current, dirs, files in os.walk(root):
            directory = Path(current)
            dirs[:] = sorted(d for d in dirs if not EXCLUDED.fullmatch(d))
            files = sorted(files)
            config = directory / 'dccmake.txt'
            c_outputs = set()
            if config.is_file():
                data = settings(config)
                if 'dcc-projects' in data:
                    dirs[:] = []
                    if not assembly_only:
                        children = members(directory, targets)
                        jobs.append(Job('composite', directory, config, ','.join(x.output for x in children), targets, members=children))
                    continue
                job = output_job(directory, targets, config)
                if job.kind == 'dcc':
                    c_outputs.add(Path(job.output).stem)
                if not assembly_only:
                    jobs.append(job)
            else:
                for filename in files:
                    source = directory / filename
                    if source.suffix.lower() == '.c':
                        output = source.stem.upper()
                        c_outputs.add(output)
                        if not assembly_only:
                            jobs.append(Job('dcc', directory, source, output + '.COM', targets,
                                            [f'dcc-input={filename}', f'dcc-output={output}', 'dcc-build-dir=build']))
            for filename in files:
                source = directory / filename
                if source.suffix.lower() == '.asm' and source.stem.upper() not in c_outputs:
                    jobs.append(Job('asm', directory, source, source.stem.upper() + '.COM', targets))
                elif source.suffix.lower() == '.bas' and not assembly_only:
                    jobs.append(Job('basic', directory, source, filename.upper(), targets))
    jobs.sort(key=lambda job: job.kind != 'library')
    destinations = set()
    for job in jobs:
        for artifact in job.members or [job]:
            if not NAME.fullmatch(artifact.output):
                raise ValueError(f'Expected an 8.3 CP/M filename: {artifact.output}')
            for drive in artifact.targets:
                key = (drive, artifact.output)
                if key in destinations:
                    raise ValueError(f'Duplicate application destination: {drive}:{artifact.output}')
                destinations.add(key)
    return jobs


def dcc_paths(job, args, repo):
    data = settings(job.directory / 'dccmake.txt') if (job.directory / 'dccmake.txt').is_file() else {}
    for arg in args:
        if '=' in arg:
            key, value = arg.split('=', 1)
            data[key.lower()] = value
    build = (job.directory / data.get('dcc-build-dir', 'build')).resolve()
    app = job.directory.resolve()
    repo = repo.resolve()
    if build == app or build in app.parents or build == repo or build in repo.parents:
        raise ValueError(f'Unsafe build directory: {build}')
    return build, job.directory / job.output


def build_dcc(job, args, dccmake, env, repo, collect=False):
    build, output = dcc_paths(job, args, repo)
    if not collect:
        if build.exists():
            shutil.rmtree(build)
        output.unlink(missing_ok=True)
        subprocess.run([dccmake, *args], cwd=job.directory, env=env, check=True)
    shutil.move(str(build / job.output), str(output))
    if job.output.endswith('.COM'):
        shutil.rmtree(build)


def build_asm(job, dcc_dir, ntvcm):
    source, base = job.source, job.source.stem.upper()
    first = source.read_text(errors='replace').splitlines()[0]
    dcc = bool(re.fullmatch(r'\s*;\s*dcc stage-\d+[a-z]? output\s*', first, re.I))
    standalone = bool(re.fullmatch(r'\s*;\s*altair-z80 standalone\s*', first, re.I))
    with tempfile.TemporaryDirectory(prefix='sbc-asm-') as tmp:
        work = Path(tmp)
        if dcc or standalone:
            def tool(name):
                path = dcc_dir / (name + ('.exe' if os.name == 'nt' else ''))
                if not path.is_file():
                    raise ValueError(f'Required DCC tool not found: {path}')
                return str(path)
            shutil.copyfile(source, work / f'{base}.MAC')
            modules = [base]
            if dcc:
                shutil.copyfile(dcc_dir / 'DCCRTL.MAC', work / 'DCCRTL.MAC')
                subprocess.run([tool('dccrtlstrip'), '-r', 'DCCRTL.MAC', '-o', 'RTLMIN.MAC', f'{base}.MAC'], cwd=work, check=True)
                modules.insert(0, 'RTLMIN')
            for module in modules:
                subprocess.run([tool('m80c'), f'={module}.MAC', '/X', '/O', '/Z', '/L', '/C'], cwd=work, check=True)
            subprocess.run([tool('l80c'), f"/P:100,{','.join(modules)},{base}/N/E/Y"], cwd=work, check=True)
        else:
            for name in ('M80.COM', 'L80.COM'):
                matches = [p for p in dcc_dir.iterdir() if p.name.upper() == name]
                if len(matches) != 1:
                    raise ValueError(f'{name} not found in {dcc_dir}')
                shutil.copyfile(matches[0], work / name)
            text = source.read_text().rstrip('\x1a')
            text = re.sub(r'\r?\n', '\r\n', text)
            (work / f'{base}.ASM').write_bytes(('ASEG\r\n' + text + '\x1a').encode())
            for tool, arguments in [('M80', f'{base},{base}={base}.ASM'), ('L80', f'{base},{base}/N/E')]:
                result = subprocess.run([ntvcm, tool, arguments], cwd=work, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, check=True)
                print(result.stdout, flush=True)
                if (tool == 'M80' and not re.search(r'No Fatal error\(s\)', result.stdout, re.I)) or (tool == 'L80' and re.search(r'^\s*\?|undefined|fatal error|origin below|overlap|multiply defined|disk full|insufficient', result.stdout, re.I | re.M)):
                    raise ValueError(f'{tool} reported errors for {source}')
        built = work / f'{base}.COM'
        if not built.is_file() or not built.stat().st_size:
            raise ValueError(f'Assembler did not produce a nonempty {base}.COM')
        shutil.copyfile(built, job.directory / built.name)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('-d', '--destination', type=Path, required=True,
                        help='directory containing the native disk images to update')
    parser.add_argument('--drive', type=str.upper, choices=(*'ABCD', 'ALL'), default='ALL',
                        help='build and update one drive or all drives (default), including shared apps')
    parser.add_argument('--assembly-only', action='store_true')
    parser.add_argument('--list-only', action='store_true')
    parser.add_argument('--dcc-directory', type=Path, default=os.environ.get('DCC_DIR'))
    parser.add_argument('--dccmake', default='dccmake')
    parser.add_argument('--library-linker', default=os.environ.get('DCC_L80CC'))
    parser.add_argument('--ntvcm', default=str(Path(os.environ['NTVCM_DIR']) / 'ntvcm') if os.environ.get('NTVCM_DIR') else 'ntvcm')
    for drive in 'abcd':
        parser.add_argument(f'--disk-{drive}', type=Path)
    args = parser.parse_args()
    apps = APPS
    drives = 'ABCD' if args.drive == 'ALL' else args.drive
    if args.list_only:
        for job in discover(apps, args.assembly_only, drives):
            print(f'{job.kind:10} {job.output:30} {job.targets:4} {job.source}')
        return
    destination = args.destination.expanduser().resolve()
    if not destination.is_dir():
        raise ValueError(f'Disk destination is not a directory: {destination}')
    names = ('drive_a_cpm63k.img', 'drive_b_bdsc.img', 'drive_c_escape.img', 'drive_d_blank.img')
    disks = []
    for drive in drives:
        name = names['ABCD'.index(drive)]
        path = (getattr(args, f'disk_{drive.lower()}') or destination / name).expanduser().resolve()
        if not path.is_file() or path.stat().st_size != 524288:
            raise ValueError(f'Expected an existing 512 KiB image for drive {drive.upper()}: {path}')
        disks.append(path)
    if len(set(disks)) != len(disks):
        raise ValueError('Expected distinct disk images')
    dccmake = str(args.dcc_directory / ('dccmake.exe' if os.name == 'nt' else 'dccmake')) if args.dcc_directory and args.dccmake == 'dccmake' else args.dccmake
    dccmake = shutil.which(dccmake)
    ntvcm = shutil.which(args.ntvcm)
    if not dccmake or not ntvcm:
        raise ValueError('dccmake and ntvcm must be available on PATH or specified explicitly')
    dcc_dir = Path(args.dcc_directory or Path(dccmake).parent).resolve()
    env = dict(os.environ, DCC_DIR=str(dcc_dir), NTVCM_DIR=str(Path(ntvcm).parent))
    if args.library_linker:
        linker = shutil.which(args.library_linker)
        if not linker:
            raise ValueError(f'Library linker not found: {args.library_linker}')
    else:
        linker = None
    build_root = ROOT / 'build'
    build_root.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='cpm-apps-', dir=build_root) as tmp:
        workspace = Path(tmp)
        shutil.copytree(apps, workspace / 'Apps', ignore=shutil.ignore_patterns('.git'))
        jobs = discover(workspace / 'Apps', args.assembly_only, drives)
        for drive in drives:
            (workspace / 'files' / drive).mkdir(parents=True)
        start = time.monotonic()
        print(f'Building {len(jobs)} build units.', flush=True)
        for index, job in enumerate(jobs, 1):
            print(f'[{index}/{len(jobs)}] {job.output} ({job.kind}) -> {job.targets}', flush=True)
            arguments = list(job.arguments)
            if job.kind in ('library', 'composite') and linker:
                arguments.append(f'dcc-library-linker={linker}')
            if job.source.suffix.lower() == '.c':
                arguments += [f'dcc-runtime={dcc_dir / "DCCRTL.MAC"}', f'dcc-include-directory={dcc_dir}']
            if job.kind == 'composite':
                for member in job.members:
                    dcc_paths(member, [], workspace)
                    (member.directory / member.output).unlink(missing_ok=True)
                subprocess.run([dccmake, *arguments], cwd=job.directory, env=env, check=True)
                for member in job.members:
                    build_dcc(member, [], dccmake, env, workspace, collect=True)
            elif job.kind in ('dcc', 'library'):
                build_dcc(job, arguments, dccmake, env, workspace)
            elif job.kind == 'asm':
                build_asm(job, dcc_dir, ntvcm)
            for artifact in job.members or [job]:
                source = artifact.source if artifact.kind == 'basic' else artifact.directory / artifact.output
                for drive in artifact.targets:
                    with source.open('rb') as src, (workspace / 'files' / drive / artifact.output).open('xb') as dst:
                        shutil.copyfileobj(src, dst)
        print(f'BUILD ALL PASS: {len(jobs)} build units ({int((time.monotonic()-start)*1000)} ms)', flush=True)
        subprocess.run([sys.executable, str(APPS / 'install-cpm-apps.py'),
                        str(workspace), *map(str, disks)], check=True)
    print('CP/M application disks ready', flush=True)


if __name__ == '__main__':
    try:
        main()
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        sys.exit(f'CP/M application build failed: {error}')
