import test from 'node:test';
import assert from 'node:assert/strict';
import {scan, audit} from './audit.mjs';

function words(...values) {
    const data = Buffer.alloc(values.length * 4);
    values.forEach((v, i) => data.writeUInt32LE(v, 4 * i));
    return data;
}

test('signed low halves and register matching', () => {
    const sites = scan(words(0x3c08089d, 0x8d09c438, 0x3c0a09a5, 0x254bf0c4, 0x8d09f0c4));
    assert.deepEqual(sites.map(s => s.target), ['GameSys', 'PlayerManager']);
    assert.equal(sites[0].pc, '0x09a5f244');
});

test('loop bound, conditional back edge and direct call', () => {
    for (const bound of [4, 6]) {
        const code = words(0x0e200001, 0x25080001, 0x2d090000 + bound, 0x1520fffc, 0);
        const [site] = scan(code);
        assert.equal(site.bound, bound);
        assert.equal(site.start, '0x09a5f240');
        assert.deepEqual(site.calls, ['0x08800004']);
    }
    for (const branch of [0x15200001, 0x1500fffd, 0x1520ff80])
        assert.deepEqual(scan(words(0, 0x29090004, branch)), []);
});

test('reject incomplete and unknown inputs', () => {
    assert.throws(() => scan(Buffer.alloc(7)), /unaligned/);
    assert.throws(() => audit(Buffer.alloc(724352)), /ULES01213/);
});

import {observe, compare} from './slots.mjs';

test('six EU pointer slots, identity changes and invalid reads', () => {
    const ram = Buffer.alloc(0x1800000);
    ram.writeUInt32LE(0x08801000, 0x089cc438 - 0x08800000);
    ram.writeUInt32LE(0x08802000, 0x09a4f0c4 - 0x08800000);
    ram.writeUInt32LE(0x08803000, 0x200c);
    const a = observe(ram);
    ram.writeUInt32LE(0x08804000, 0x201c);
    ram.writeUInt32LE(0x08804000, 0x2020);
    const b = observe(ram);
    const delta = compare(a, b);
    assert.equal(delta.slots[4].state, 'appeared');
    assert.equal(delta.slots[5].alias, true);
    assert.equal(compare(b, a).slots[4].state, 'cleared');
    assert.equal(JSON.stringify(delta).includes(String(0x08804000)), false);
    ram[0x1028] = 6;
    assert.throws(() => observe(ram), /index/);
    ram[0x1028] = 0;
    for (const ptr of [0x08801001, 0x0a000000, 0xfffffffc]) {
        ram.writeUInt32LE(ptr, 0x2020);
        assert.throws(() => observe(ram), /pointer/);
    }
    assert.throws(() => observe(ram.subarray(4)), /Expected/);
});

test('direct and indexed manager fields with kills and control-flow barriers', () => {
    const prefix = [0x3c0809a5, 0x8d09f0c4]; // t1 = PlayerManager*
    const uses = (...body) => scan(words(...prefix, ...body)).find(s => s.uses)?.uses ?? [];
    const direct = uses(0x8d2a001c, 0xad200020, 0xad2a000c, 0xad2a0024);
    assert.deepEqual(direct.map(s => [s.operation, s.slot]), [['read', 4], ['clear', 5], ['write', 0]]);
    // t2 = a0 << 2, t3 = t1 + t2, store t4 to 12(t3)
    assert.equal(uses(0x00045080, 0x012a5821, 0xad6c000c)[0].indexAtShift, 4);
    for (const barrier of [0x0e200001, 0x25290004, 0x8d290000, 0x10000003])
        assert.deepEqual(uses(barrier, 0xad200020), []);
});

import {inspect, resident} from './resident.mjs';

test('manager argument in a direct call delay slot', () => {
    const hits = scan(words(0x3c0809a5, 0x0e200001, 0x8d04f0c4));
    assert.equal(hits[0].callee, '0x08800004');
    assert.equal(hits[0].argument, 0);
    assert.equal(hits[0].call, '0x09a5f244');
});

test('resident accessor evidence needs bound, index, field and return', () => {
    const sequence = [0x2ca80006, 0x00054880, 0x00895021, 0x8d42000c, 0x03e00008];
    assert.deepEqual(inspect(sequence), {negativeGuardCandidate:false});
    for (let i = 0; i < sequence.length; ++i)
        assert.equal(inspect(sequence.filter((_, n) => n !== i)), null);
    assert.throws(() => resident(Buffer.alloc(256)), /Unknown/);
});

import {graphicsEdges, replay} from './replay.mjs';

test('EU block replay refuses an unrecognised executable', () => {
    assert.throws(() => replay(Buffer.alloc(1024), Buffer.alloc(64)), /ULES01213/);
});

test('graphics scan separates direct, tail and register targets across windows', () => {
    const start = 0x08866e10;
    const jump = (op, target) => (op << 26) | ((target >>> 2) & 0x03ffffff);
    const code = new Map([
        [start, jump(3, 0x088673cc)],
        [start + 4, jump(2, start + 12)], // local jump is omitted
        [start + 8, jump(2, 0x08867ec8)],
        [0x08867f30, (25 << 21) | (31 << 11) | 9],
        [0x08867f34, jump(3, 0x08866708)],
        [0x088ae324, (11 << 26) | 4],
        [0x0889c9a4, (10 << 26) | 4],
    ]);
    const read = pc => code.get(pc) ?? 0;
    const {windows, admission} = graphicsEdges(read);
    assert.deepEqual(windows.map(w => w.edges.length), [2,0,1,1]);
    assert.deepEqual(windows[0].edges, [
        {site:'0x08866e10', delay:'0x08866e14', kind:'jal', target:'0x088673cc'},
        {site:'0x08866e18', delay:'0x08866e1c', kind:'j', target:'0x08867ec8'},
    ]);
    assert.deepEqual(windows[2].edges, [
        {site:'0x08867f30', delay:'0x08867f34', kind:'jalr', sourceRegister:25},
    ]);
    assert.deepEqual(admission.map(a => a.expectedCompareToFour), [true,true]);
    code.set(0x088ae324, (10 << 26) | 4);
    code.set(0x0889c9a4, (10 << 26) | 5);
    assert.deepEqual(graphicsEdges(read).admission.map(a => a.expectedCompareToFour), [false,false]);
});
