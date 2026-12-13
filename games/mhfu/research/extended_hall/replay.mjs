// EU only. Interpret bounded instruction ranges from the user's prepared ELF.
// No guest runtime, save, network, arbitrary entry point or executable output.
import {readFileSync} from 'node:fs';
import {createHash} from 'node:crypto';
import {pathToFileURL} from 'node:url';
import assert from 'node:assert/strict';
import {audit} from './audit.mjs';

function image(elf) {
    if (createHash('sha1').update(elf).digest('hex') !== '04b60ee797bd628faa0525ebd52186fa05967963')
        throw Error('Expected prepared ULES01213 v1.01 ELF');
    const sections = [];
    const u32 = i => elf.readUInt32LE(i);
    for (let i = 0; i < elf.readUInt16LE(48); ++i) {
        const p = u32(32) + i*elf.readUInt16LE(46);
        if (u32(p+4) === 1 && (u32(p+8) & 4))
            sections.push({base:u32(p+12), offset:u32(p+16), size:u32(p+20)});
    }
    return pc => {
        const s = sections.find(x => x.base <= pc && pc+4 <= x.base+x.size);
        assert(s && !(pc & 3));
        return u32(s.offset + pc - s.base);
    };
}

// Minimal Allegrex subset for these blocks, including likely-branch annulment.
// All data addresses index a short synthetic buffer. The only possible stores
// are to the synthetic descriptor array. Fail on any unmodelled operation.
function run(fetch, start, end, regs, data, writable = 0, backEdge = null) {
    let pc = start, delay;
    for (let steps = 0; steps < 256; ++steps) {
        if (delay === undefined && (pc === end || pc === backEdge)) return pc;
        assert(pc >= start && pc < end);
        const w = fetch(pc), op = w >>> 26, fn = w & 63;
        const rs = (w >>> 21) & 31, rt = (w >>> 16) & 31, rd = (w >>> 11) & 31;
        const a = regs[rs], b = regs[rt], imm = (w << 16) >> 16;
        const pending = delay;
        delay = undefined;
        function branch(taken, likely = false) {
            assert.equal(pending, undefined);
            if (!taken && likely) pc += 4;
            else delay = taken ? pc + 4 + imm*4 : pc + 8;
        }
        if (!op && fn === 0) regs[rd] = b << ((w >>> 6) & 31);
        else if (!op && fn === 4) regs[rd] = b << (a & 31);
        else if (!op && fn === 33) regs[rd] = a+b;
        else if (!op && fn === 37) regs[rd] = a|b;
        else if (op === 1 && rt === 2) branch(a < 0, true);
        else if (op === 4) branch(a === b);
        else if (op === 5 || op === 21) branch(a !== b, op === 21);
        else if (op === 7) branch(a > 0);
        else if (op === 9) regs[rt] = a+imm;
        else if (op === 10) regs[rt] = Number(a < imm);
        else if (op === 12) regs[rt] = a & (w & 65535);
        else if (op === 35) {
            assert.equal((a+imm) & 3, 0);
            regs[rt] = data.readInt32LE(a+imm);
        } else if (op === 32) regs[rt] = data.readInt8(a+imm);
        else if (op === 36) regs[rt] = data.readUInt8(a+imm);
        else if (op === 40) {
            assert(a+imm >= 0 && a+imm < writable);
            data.writeUInt8(b & 255, a+imm);
        } else throw Error('Unsupported operation at ' + pc.toString(16));
        regs[0] = 0;
        pc = pending ?? pc+4;
    }
    throw Error('Block did not terminate');
}

export function replay(elf, lobby) {
    const fetch = image(elf);
    assert.equal(audit(lobby).overlay, 'lobby_task');
    // Cross-check mapped PCs against actual direct edges (header included).
    for (const [site, target] of [
        [0x09a6dffc,0x088994ac], [0x09a6e138,0x09a7c9b8], [0x09a7c95c,0x09a7d598],
        [0x09a7d5e4,0x088dcebc], [0x09a7d5fc,0x088db534], [0x09a7d60c,0x088dba0c],
        [0x09a7d7a0,0x088dbbbc], [0x09a7d7c8,0x088dbf3c], [0x09a7d7f0,0x088db608],
    ]) {
        const w = lobby.readUInt32LE(site - 0x09a5f200);
        assert.equal(w >>> 26, 3);
        assert.equal((w & 0x03ffffff)*4, target);
    }
    // Stop before JR RA. Both functions have a NOP in the return delay slot.
    for (let mask = 0; mask < 64; ++mask) {
        const manager = Buffer.alloc(36);
        for (let i = 0; i < 6; ++i)
            if (mask & (1 << i)) manager.writeInt32LE(100+i, 12+4*i);
        const regs = new Int32Array(32);
        run(fetch, 0x088db5d8, 0x088db600, regs, manager);
        assert.equal(regs[2], [0,1,2,3,4,5].find(i => !(mask & (1 << i))) ?? -1);
        for (const i of [-2147483648,-1,0,1,2,3,4,5,6,2147483647]) {
            regs.fill(0);
            regs[5] = i;
            regs[2] = -1;
            run(fetch, 0x088dcebc, 0x088dcee4, regs, manager);
            assert.equal(regs[2], i >= 0 && i < 6 ? manager.readInt32LE(12+4*i) : 0);
        }
    }

    // Only the new-peer insertion block. Local descriptor 0 is occupied.
    // Place two empty guards before the synthetic peer. No native peer cache is used.
    for (let mask = 1; mask < 16; mask += 2) {
        const data = Buffer.alloc(56);
        for (let i = 0; i < 4; ++i)
            if (mask & (1 << i)) data.fill(i+1, 8*i, 8*i+8);
        data.fill(0x92, 48);
        const expected = Buffer.from(data);
        const slot = [1,2,3].find(i => !(mask & (1 << i)));
        if (slot !== undefined) expected.fill(0x92, slot*8, slot*8+8);
        const regs = new Int32Array(32);
        regs[2] = 3;  // three pairs of identity bytes
        regs[4] = 1;  // mask seed
        regs[8] = 48; // synthetic peer
        run(fetch, 0x0889976c, 0x0889980c, regs, data, 32);
        assert.deepEqual(data, expected);
        assert.equal(regs[16], slot === undefined ? 0 : 1 << slot);
    }
    // Counterfactual: isolate the two capacity checks. Translate only the
    // comparison in the test fetch, never edit the ELF, overlay or a live buffer.
    const overlayWord = pc => lobby.readUInt32LE(pc - 0x09a5f200);
    function limit(reader, site, count) {
        const original = reader(site);
        assert.equal(original >>> 26, 10); // SLTI
        assert.equal(original & 65535, 4);
        return pc => pc === site ? (original & 0xffff0000) | count : reader(pc);
    }
    // The delay slot passes s3+0x50 as the descriptor base. A later LBU
    // uses s3+0x75 to steer a branch. A fifth inline record would alias it.
    const list = overlayWord(0x09a6e000), flag = overlayWord(0x09a6e27c);
    assert.equal(list >>> 26, 9);
    assert.equal((list >>> 21) & 31, 19);
    assert.equal((list >>> 16) & 31, 5);
    assert.equal(flag >>> 26, 36);
    assert.equal((flag >>> 21) & 31, 19);
    const overlap = (flag & 65535) - (list & 65535);
    assert.equal(overlap, 4*8 + 5);
    const routing = [];
    for (const descriptors of [4,5]) {
        const data = Buffer.alloc(56);
        data.fill(1, 0, 32); // local and three existing remotes
        data.fill(0x92, 48);
        const regs = new Int32Array(32);
        regs[2] = 3;
        regs[4] = 1;
        regs[8] = 48;
        run(limit(fetch, 0x08899800, descriptors), 0x0889976c, 0x0889980c, regs, data, 40);
        assert.equal(data[overlap], descriptors === 5 ? 0x92 : 0);
        assert.equal(regs[16], descriptors === 5 ? 16 : 0);
        assert(data.subarray(0,32).every(x => x === 1));
        assert(data.subarray(32,40).every(x => x === (descriptors === 5 ? 0x92 : 0)));
        assert(data.subarray(40,48).every(x => x === 0));
        for (const consumers of [4,5]) {
            // Execute only increment, test, back edge and its stride delay slot.
            // Never call the game job queue with an unsupported player index.
            const loop = new Int32Array(32);
            loop[18] = 3;
            loop[17] = 24;
            const pc = run(limit(overlayWord, 0x09a6e1a8, consumers),
                0x09a6e1a4, 0x09a6e1b4, loop, Buffer.alloc(0), 0, 0x09a6e010);
            assert.equal(loop[17],32);
            assert.equal(loop[18],4);
            assert.equal(pc === 0x09a6e010, consumers === 5);
            const fifthRouted = pc === 0x09a6e010 && (regs[16] & 16) !== 0;
            assert.equal(fifthRouted, descriptors === 5 && consumers === 5);
            routing.push({descriptors, consumers, fifthRouted});
        }
    }
    return {managerMasks:64, lookups:640, insertionMasks:8, lobbyCalls:9, inlineOverlap:overlap, routing};
}

if (process.argv[1] && import.meta.url === pathToFileURL(process.argv[1]).href)
    console.log(replay(readFileSync(process.argv[2]), readFileSync(process.argv[3])));
