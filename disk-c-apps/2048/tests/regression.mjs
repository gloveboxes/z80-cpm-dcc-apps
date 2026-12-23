#!/usr/bin/env node
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { spawnSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url));
const repo = path.resolve(here, '../../../..');
assert.equal(process.argv.length, 5,
    'Usage: node regression.mjs BUILD_DIR DCC_DIR NTVCM_DIR');
const [work, dcc, ntvcm] = process.argv.slice(2).map(value => path.resolve(value));
assert.equal(work !== repo && !work.startsWith(repo + path.sep), true,
    'Use a build directory outside the checkout');
fs.mkdirSync(work, { recursive: true });
const env = { ...process.env, DCC_DIR: dcc, NTVCM_DIR: ntvcm,
    PATH: [dcc, ntvcm, process.env.PATH].join(path.delimiter) };

function run(command, args, cwd = repo) {
    const result = spawnSync(command, args, {
        cwd, env, encoding: 'utf8', timeout: 180000, maxBuffer: 4 * 1024 * 1024,
    });
    const output = (result.stdout ?? '') + (result.stderr ?? '');
    assert(!result.error, String(result.error));
    assert.equal(result.status, 0, output);
    return output;
}

const app = path.resolve(here, '..');
const build = path.join(work, 'build');
run(path.join(dcc, 'dccmake'), [`dcc-build-dir=${build}`], app);
const symbols = fs.readFileSync(path.join(build, '2048.SYM'), 'utf8');
const bssEnd = symbols.match(/([0-9A-F]{4})\s+__BSSE\b/);
assert(bssEnd && parseInt(bssEnd[1], 16) + 1024 < 0xf000,
    'Code, static storage and reserved stack must fit CP/M memory');

const executable = path.join(build, '2048.COM');
const testExecutable = path.join(work, 'test_2048');
run(process.env.CC ?? 'cc', ['-x', 'c', '-std=c11', '-O2',
    '-Wall', '-Wextra', '-Werror', '-Wstrict-prototypes',
    '-fsanitize=address,undefined', path.join(here, 'test_2048.c'),
    '-o', testExecutable]);
const hostRun = fs.mkdtempSync(path.join(work, 'host-run-'));
try {
    console.log(run(testExecutable, [], hostRun).trim());
} finally {
    fs.rmSync(hostRun, { recursive: true, force: true });
}
const fixtureBuild = path.join(work, 'best-fixture-build');
run(path.join(dcc, 'dccmake'), [
    'dcc-input=tests/BSTTEST.C, ../../COMMON/DXSVC.C',
    'dcc-output=BSTTEST', `dcc-build-dir=${fixtureBuild}`,
], app);
const fixtureRun = fs.mkdtempSync(path.join(work, 'best-fixture-run-'));
const fixture = path.join(fixtureBuild, 'BSTTEST.COM');
try {
    assert.match(run(path.join(ntvcm, 'ntvcm'), [fixture], fixtureRun),
        /PASS: best score saved/);
    assert.match(run(path.join(ntvcm, 'ntvcm'), [fixture], fixtureRun),
        /PASS: best score restored/);
} finally {
    fs.rmSync(fixtureRun, { recursive: true, force: true });
}
console.log('2048 target persistence: save and relaunch PASS');
console.log(`2048 regression PASS: ${fs.statSync(executable).size} byte COM; disk images untouched`);
