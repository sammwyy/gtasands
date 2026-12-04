import assert from 'node:assert/strict';
import {spawnSync} from 'node:child_process';
import {createHash} from 'node:crypto';
import {mkdir, mkdtemp, readFile, writeFile} from 'node:fs/promises';
import {tmpdir} from 'node:os';
import {join, resolve} from 'node:path';
import test from 'node:test';

const root = resolve(import.meta.dirname, '../..');

function run(program, args, cwd = root, env = {}) {
    const result = spawnSync(program, args, {
        cwd, encoding: 'utf8', env: {...process.env, ...env}
    });
    assert.equal(result.status, 0, result.error?.message || result.stderr);
    return result.stdout;
}

test('C manifest exporter preserves browser rules and applies TOML changes', async () => {
    run('make', ['-f', 'tools/portable/Makefile', 'build/asset_manifest']);
    const temp = await mkdtemp(join(tmpdir(), 'native-manifest-'));
    const path = join(temp, 'resources.json');
    run(join(root, 'build/asset_manifest'), ['--output', path]);
    assert.equal(await readFile(path, 'utf8'),
        await readFile(join(root, 'web/resources.json'), 'utf8'));
    const toml = (await readFile(join(root, 'resources.toml'), 'utf8'))
        .replace('texture_scale = 1.0', 'texture_scale = 0.75') +
        '\n[escaped]\nkind = "copy"\nsrc = ["extras/back\\\\slash", ' +
        "'literal\\path']\n";
    const config = join(temp, 'resources.toml');
    await writeFile(config, toml);
    run(join(root, 'build/asset_manifest'), ['--config', config, '--output', path]);
    const manifest = JSON.parse(await readFile(path, 'utf8'));
    assert.equal(manifest.global.texture_scale, 0.75);
    assert.equal(manifest.sections.gta3_img.rule[0].model.ratio, 0.25);
    assert.equal(manifest.global.source, undefined);
    assert.deepEqual(manifest.sections.escaped.src,
        ['extras/back\\slash', 'literal\\path']);
    await writeFile(config, `${toml}\n[broken]\nkind = "copy"\nsrc = ["bad\\q"]\n`);
    const invalid = spawnSync(join(root, 'build/asset_manifest'),
        ['--config', config, '--output', path], {cwd: root, encoding: 'utf8'});
    assert.notEqual(invalid.status, 0);
    assert.equal((JSON.parse(await readFile(path, 'utf8'))).global.texture_scale, 0.75);
});

test('C asset CLI copies originals, caches outputs and invalidates changed sources', async () => {
    run('make', ['-f', 'tools/portable/Makefile', 'build/asset_build']);
    const temp = await mkdtemp(join(tmpdir(), 'native-assets-'));
    const source = join(temp, 'source with spaces');
    const output = join(temp, 'output with spaces');
    const input = join(source, 'data/maps/test.dat');
    await mkdir(join(input, '..'), {recursive: true});
    await writeFile(input, 'first');
    const same = spawnSync(join(root, 'build/asset_build'),
        ['--source', source, '--output', join(source, '.'), '--section', 'data'],
        {cwd: root, encoding: 'utf8'});
    assert.notEqual(same.status, 0);
    assert.match(same.stderr, /Source and output directories must differ/);
    assert.equal(await readFile(input, 'utf8'), 'first');
    const args = ['--source', source, '--output', output, '--section', 'data'];
    assert.match(run(join(root, 'build/asset_build'), args), /Converting data/);
    assert.equal(await readFile(join(output, 'data/maps/test.dat'), 'utf8'), 'first');
    assert.match(run(join(root, 'build/asset_build'), args), /data: cached/);
    await writeFile(input, 'second version');
    assert.match(run(join(root, 'build/asset_build'), args), /Converting data/);
    assert.equal(await readFile(join(output, 'data/maps/test.dat'), 'utf8'), 'second version');
    const staged = join(temp, 'staged');
    run(join(root, 'build/asset_build'),
        ['sync', '--source', source, '--output', staged, '--section', 'data']);
    assert.equal(await readFile(join(staged, 'data/maps/test.dat'), 'utf8'),
        'second version');
});

test('C sync discovers newly configured asset sections without code changes', async () => {
    run('make', ['-f', 'tools/portable/Makefile', 'build/asset_build']);
    const temp = await mkdtemp(join(tmpdir(), 'native-section-'));
    const source = join(temp, 'original');
    const file = join(source, 'extras/custom.txt');
    await mkdir(join(file, '..'), {recursive: true});
    await writeFile(file, 'custom content');
    const manifest = JSON.parse(await readFile(join(root, 'web/resources.json'), 'utf8'));
    manifest.sections.zzz_new_section = {kind: 'copy', src: ['extras/*.txt']};
    manifest.sections.zzz_empty_pack = {
        kind: 'files', src: ['extras/*.dff'], pack: 'models/empty.dspk'
    };
    manifest.sections.zzz_missing_copy = {
        kind: 'copy', src: ['extras/missing*.txt']
    };
    await mkdir(join(temp, 'web'));
    await writeFile(join(temp, 'web/resources.json'), JSON.stringify(manifest));
    run(join(root, 'build/asset_build'),
        ['sync', '--source', source, '--output', join(temp, 'staged')], temp);
    assert.equal(await readFile(join(temp, 'staged/extras/custom.txt'), 'utf8'),
        'custom content');
    run(join(root, 'build/asset_build'),
        ['--source', source, '--output', join(temp, 'converted'),
            '--section', 'zzz_new_section'], temp);
    assert.equal(await readFile(join(temp, 'converted/extras/custom.txt'), 'utf8'),
        'custom content');
    const empty = spawnSync(join(root, 'build/asset_build'),
        ['--source', source, '--output', join(temp, 'converted'),
            '--section', 'zzz_empty_pack'], {cwd: temp, encoding: 'utf8'});
    assert.notEqual(empty.status, 0);
    assert.match(empty.stderr, /No source files matched packed asset/);
    const missing = spawnSync(join(root, 'build/asset_build'),
        ['--source', source, '--output', join(temp, 'converted'),
            '--section', 'zzz_missing_copy'], {cwd: temp, encoding: 'utf8'});
    assert.notEqual(missing.status, 0);
    assert.match(missing.stderr, /No assets produced by section/);
});

test('corrupt radar tiles fail conversion rather than silently producing gaps', async () => {
    run('make', ['-f', 'tools/portable/Makefile', 'build/asset_build']);
    const temp = await mkdtemp(join(tmpdir(), 'native-radar-error-'));
    const source = join(temp, 'original');
    await mkdir(join(source, 'models'), {recursive: true});
    const img = Buffer.alloc(4096);
    img.write('VER2', 0);
    img.writeUInt32LE(1, 4);
    img.writeUInt32LE(1, 8);
    img.writeUInt16LE(1, 12);
    img.write('radar0.txd', 16);
    await writeFile(join(source, 'models/radar.img'), img);
    const manifest = JSON.parse(await readFile(join(root, 'web/resources.json'), 'utf8'));
    manifest.sections.radar.src = 'models/radar.img';
    await mkdir(join(temp, 'web'));
    await writeFile(join(temp, 'web/resources.json'), JSON.stringify(manifest));
    const result = spawnSync(join(root, 'build/asset_build'),
        ['--source', source, '--output', join(temp, 'converted'),
            '--section', 'radar'], {cwd: temp, encoding: 'utf8'});
    assert.notEqual(result.status, 0);
    assert.match(result.stderr, /Failed converting radar tile 0/);
});

test('native release mirror validates cached ROM without network access', async () => {
    run('make', ['-f', 'tools/portable/Makefile', 'build/asset_mirror']);
    const temp = await mkdtemp(join(tmpdir(), 'native-mirror-'));
    const file = join(temp, '123/gtasads.nds');
    await mkdir(join(file, '..'), {recursive: true});
    await writeFile(file, 'rom');
    const digest = createHash('sha256').update('rom').digest('hex');
    assert.equal(run(join(root, 'build/asset_mirror'), ['--hash', file]).trim(), digest);
    const metadata = join(temp, 'release.json');
    await writeFile(metadata, JSON.stringify({assets: [{
        name: 'gtasads.nds', id: 123, size: 3, digest: `sha256:${digest}`,
        browser_download_url: 'https://github.com/sammwyy/gtasands/releases/download/v1/gtasads.nds'
    }]}));
    assert.match(run(join(root, 'build/asset_mirror'),
        ['--metadata', metadata, '--output', temp]), /Verified release ROM/);
    await writeFile(file, 'modified');
    const mismatch = spawnSync(join(root, 'build/asset_mirror'),
        ['--metadata', metadata, '--output', temp], {cwd: root, encoding: 'utf8'});
    assert.notEqual(mismatch.status, 0);
    assert.equal(await readFile(file, 'utf8'), 'modified');
    await writeFile(metadata, (await readFile(metadata, 'utf8')).replace('"id":123', '"id":NaN'));
    const malformed = spawnSync(join(root, 'build/asset_mirror'),
        ['--metadata', metadata, '--output', temp], {cwd: root, encoding: 'utf8'});
    assert.notEqual(malformed.status, 0);
});

test('C emulator runner writes isolated DS config without Node', async t => {
    if (process.platform === 'win32') return t.skip('POSIX emulator runner');
    run('make', ['-f', 'tools/portable/Makefile', 'build/asset_run']);
    const temp = await mkdtemp(join(tmpdir(), 'native-run-'));
    await mkdir(join(temp, 'build'), {recursive: true});
    await writeFile(join(temp, 'build/fat-gtasads.nds'), 'rom');
    run(join(root, 'build/asset_run'), ['ds', 'rom', '/bin/true'], temp,
        {HOME: temp, MELONDS_CONFIG: join(temp, 'missing.toml')});
    const config = await readFile(join(temp, 'build/emulator/ds-rom/melonDS/melonDS.toml'), 'utf8');
    assert.match(config, /ConsoleType = 0/);
    assert.match(config, /Enable = false/);
});
