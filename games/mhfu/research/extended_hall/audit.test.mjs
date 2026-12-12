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
    assert.equal(sites[0].pc, '0x09a5f204');
});

test('loop bound, conditional back edge and direct call', () => {
    for (const bound of [4, 6]) {
        const code = words(0x0e200001, 0x25080001, 0x2d090000 + bound, 0x1520fffc, 0);
        const [site] = scan(code);
        assert.equal(site.bound, bound);
        assert.equal(site.start, '0x09a5f200');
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
