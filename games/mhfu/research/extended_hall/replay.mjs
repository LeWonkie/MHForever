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
        if (u32(p+4) === 1 && (u32(p+8) & 2))
            sections.push({base:u32(p+12), offset:u32(p+16), size:u32(p+20), code:u32(p+8)&4});
    }
    return (pc, code = true) => {
        const s = sections.find(x => (!code || x.code) && x.base <= pc && pc+4 <= x.base+x.size);
        assert(s && !(pc & 3));
        return u32(s.offset + pc - s.base);
    };
}

// Minimal Allegrex subset for these blocks, including likely-branch annulment.
// Only the synthetic descriptor or job prefix can be written.
function run(fetch, start, end, regs, data, writable = 0, backEdge = null) {
    let pc = start, delay;
    for (let steps = 0; steps < 16384; ++steps) {
        // Model the eight-byte clear after the JAL delay slot.
        if (pc === 0x0880c464 && start === 0x088994c8) {
            assert.equal(regs[5], 0);
            assert.equal(regs[6], 8);
            assert(regs[4] >= 8 && regs[4]+8 <= writable);
            data.fill(0, regs[4], regs[4]+8);
            regs[2] = regs[4];
            pc = regs[31];
            continue;
        }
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
        else if (w === 0x03e00008) {
            assert.equal(pending, undefined);
            assert.equal(regs[31], end);
            delay = end;
        }
        else if (!op && fn === 33) regs[rd] = a+b;
        else if (!op && fn === 35) regs[rd] = a-b;
        else if (!op && fn === 36) regs[rd] = a&b;
        else if (!op && fn === 37) regs[rd] = a|b;
        else if (!op && fn === 42) regs[rd] = Number(a < b);
        else if (w === 0x7c0b4c20) regs[9] = (regs[11] << 24) >> 24; // SEB
        else if (op === 1 && rt === 2) branch(a < 0, true);
        else if (op === 3 && (w & 0x03ffffff)*4 === 0x0880c464) {
            assert.equal(pending, undefined);
            regs[31] = pc+8;
            delay = 0x0880c464;
        }
        else if (op === 4 || op === 20) branch(a === b, op === 20);
        else if (op === 5 || op === 21) branch(a !== b, op === 21);
        else if (op === 6) branch(a <= 0);
        else if (op === 7) branch(a > 0);
        else if (op === 9) regs[rt] = a+imm;
        else if (op === 10) regs[rt] = Number(a < imm);
        else if (op === 11) regs[rt] = Number((a >>> 0) < (imm >>> 0));
        else if (op === 12) regs[rt] = a & (w & 65535);
        else if (op === 13) regs[rt] = a | (w & 65535);
        else if (op === 14) regs[rt] = a ^ (w & 65535);
        else if (op === 15) regs[rt] = w << 16;
        else if (op === 35 || op === 49) {
            assert.equal((a+imm) & 3, 0);
            regs[op === 49 ? 32+rt : rt] = data.readInt32LE(a+imm);
        } else if (op === 33) {
            assert.equal((a+imm) & 1, 0);
            regs[rt] = data.readInt16LE(a+imm);
        } else if (op === 32) regs[rt] = data.readInt8(a+imm);
        else if (op === 36) regs[rt] = data.readUInt8(a+imm);
        else if ([40,41,43,57].includes(op)) {
            const size = op === 40 ? 1 : op === 41 ? 2 : 4;
            assert(a+imm >= 0 && a+imm+size <= writable && (a+imm)%size === 0);
            if (size === 4) data.writeInt32LE(op === 57 ? regs[32+rt] : b, a+imm);
            else data.writeUIntLE(b & (size === 1 ? 255 : 65535), a+imm, size);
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
    const pipeline = admission(fetch, overlayWord, limit);
    const graphics = graphicsLayout(fetch,overlayWord);
    return {managerMasks:64, lookups:640, insertionMasks:8, lobbyCalls:9, inlineOverlap:overlap, routing, pipeline, graphics};
}

// EU getPlayerFixVram, including the addition in the JR delay slot.
// Only two read sources are allowed. No guest pointers are dereferenced.
function graphicsLayout(fetch,overlay) {
    const args = new Int32Array(32);
    run(overlay,0x09a6c7b4,0x09a6c7c0,args,Buffer.alloc(0));
    assert.equal(overlay(0x09a6c7c0),0x0c000000 | (0x08866aac >>> 2));
    run(overlay,0x09a6c7c4,0x09a6c7c8,args,Buffer.alloc(0));
    assert.equal(args[5],0xa6000);
    assert.equal(args[6],0x6a000);
    assert.equal(fetch(0x08867f08)&65535,6);
    assert.equal(fetch(0x08868308),0x24060006);
    const stride = args[6]/4;
    const base = 0x040e4000; // illustrative capture, not a fixed allocation
    const offsets = [0,0x5800,0x6800,0x9000,0xe800,0x12800,0x17000];
    const memory = {readInt32LE(address) {
        if (address === 0x8023c) return base;
        assert(address >= 0x089a6060 && address < 0x089a6060+4*offsets.length);
        return fetch(address,false);
    }};
    let inside = 0, outside = 0;
    for (let slot = 0; slot < 6; ++slot) {
        for (const [part,offset] of offsets.entries()) {
            const regs = new Int32Array(32);
            regs[5] = slot;
            regs[6] = part;
            regs[31] = 0x08866bd4;
            run(fetch,0x08866b8c,regs[31],regs,memory);
            assert.equal(regs[2],base+stride*slot+offset);
            if (regs[2] < base+args[6]) ++inside;
            else ++outside;
        }
    }
    assert.equal(inside,28);
    assert.equal(outside,14);
    return {stride,inside,outside};
}

// Exercise the EU reconciliation body on detached descriptors. The four SLTIs
// control pruning, duplicate search, insertion and clearing on a mode change.
function admission(fetch, overlay, limit) {
    const sys = 128, records = sys+1404, count = sys+3811, mode = sys+4821;
    const data = Buffer.alloc(mode+1);
    const record = i => records+200*i;
    const identity = i => Buffer.from([2,0,0,0,0,0x80+i,0xaa,0xbb]);
    function populate(ids) {
        data[count] = ids.length;
        ids.forEach((id,i) => {
            const p = record(i);
            identity(id).copy(data,p);
            for (let j = 0; j < 121; ++j) data[p+32+j] = (id*71+j)&255;
            data[p+191] = 2;
        });
    }
    const bounds = [0x08899610,0x08899758,0x08899800,0x08899844];
    function reconcile(capacity, expected, bits) {
        const reader = bounds.reduce((fn,pc) => limit(fn,pc,capacity),fetch);
        const regs = new Int32Array(32);
        regs[4] = sys;
        const before = Buffer.from(data);
        run(reader,0x088994c8,0x08899854,regs,data,8*capacity);
        assert.equal(regs[2],bits);
        assert.equal(expected.length,capacity);
        expected.forEach((id,i) => (id ? identity(id) : Buffer.alloc(8)).copy(before,8*i));
        assert.deepEqual(data,before);
        return regs[2];
    }
    let queueCases = 0;
    for (const capacity of [4,5]) {
        data.fill(0);
        data.fill(0xcc,8*capacity,sys);
        identity(1).copy(data);
        data[mode] = 2;
        populate([2,3,4,5]);
        const full = capacity === 5 ? [1,2,3,4,5] : [1,2,3,4];
        const mask = reconcile(capacity,full,capacity === 5 ? 30 : 14);
        if (capacity === 5) {
            // Enter with the caller's slot, mask and descriptor cursor. Supply
            // the synthetic peer object instead of loading the global pointer.
            const regs = new Int32Array(32);
            regs[16] = mask;
            regs[17] = 32-80;
            regs[18] = 4;
            run(overlay,0x09a6e010,0x09a6e070,regs,data);
            regs[7] = sys;
            run(overlay,0x09a6e078,0x09a6e130,regs,data);
            assert.equal(regs[6],record(3)+32);
            // Relocate the payload behind eight synthetic jobs and a guard.
            const payload = data.subarray(regs[6],regs[6]+121);
            for (let busy = 0; busy <= 8; ++busy) {
                const jobs = Buffer.alloc(1100+121,0xcc);
                payload.copy(jobs,1100);
                for (let i = 0; i < 8; ++i) jobs.writeUInt32LE(i < busy ? 2 : 0,132*i);
                const expected = Buffer.from(jobs);
                if (busy < 8) {
                    const p = 132*busy;
                    expected.writeUInt32LE(1,p);
                    expected.writeUInt32LE(regs[18],p+4);
                    payload.copy(expected,p+8,0,25);
                    payload.copy(expected,p+36,28);
                }
                const args = new Int32Array(64);
                args[5] = regs[18];
                args[6] = 1100;
                run(overlay,0x09a7c9b8,0x09a7cb30,args,jobs,132*8);
                assert.deepEqual(jobs,expected);
                if (busy === 0) stage(overlay,jobs.subarray(0,132),payload);
                ++queueCases;
            }
        }
        populate([5,4,3,2]);
        reconcile(capacity,full,0);
        populate([5,4,2]);
        reconcile(capacity,capacity === 5 ? [1,2,0,4,5] : [1,2,5,4],capacity === 5 ? 0 : 4);
        // With a hole before slot 4, a four-entry duplicate scan reinserts
        // the existing fifth identity into the hole on the next poll.
        reconcile(capacity,capacity === 5 ? [1,2,0,4,5] : [1,2,5,4],0);
        populate([6,5,4,2]);
        reconcile(capacity,capacity === 5 ? [1,2,6,4,5] : [1,2,5,4],capacity === 5 ? 4 : 0);
        data[mode] = 0;
        reconcile(capacity,[1,...Array(capacity-1).fill(0)],0);
    }
    return {queueCases, reconciliations:12, stagedSlot:4};
}

// Isolate the first dispatch copy, skipping lookup/removal and stopping
// before the state increment. Substitute a synthetic GameSys base of zero.
function stage(overlay,job,payload) {
    const regs = new Int32Array(64);
    const data = Buffer.alloc(1024,0xcd);
    regs[16] = 880;
    job.copy(data,regs[16]);
    const expected = Buffer.from(data);
    assert.equal(data.readUInt32LE(884),4);
    expected[608] = 1;
    payload.copy(expected,624,0,25);
    payload.copy(expected,652,28);
    run(overlay,0x09a7d614,0x09a7d618,regs,data);
    run(overlay,0x09a7d620,0x09a7d644,regs,data,840);
    regs[2] = 0;
    run(overlay,0x09a7d64c,0x09a7d78c,regs,data,840);
    assert.deepEqual(data,expected);
    // Independent lobby reset path clears the same byte for indices 1..5.
    for (const [i,pc] of [0x09a6c978,0x09a6c988,0x09a6c998,0x09a6c9a4,0x09a6c9ac].entries()) {
        const w = overlay(pc);
        assert.equal(w >>> 26,40);
        assert.equal((w >>> 16)&31,0);
        assert.equal(w & 65535,48+140*(i+1));
    }
}

// These are bounded scan windows from the EU map. The loadFile window
// uses the EU +8 hypothesis; this scan does not identify function boundaries.
const graphicsWindows = [
    ['acquirePlayerModel', 0x08866e10, 0x08866f6c],
    ['loadFileCandidate', 0x088673cc, 0x088675bc],
    ['bindPlayerModels', 0x08867ec8, 0x08867f34],
    ['modelBindingCandidate', 0x08867f34, 0x08868234],
];
const hex = n => '0x' + n.toString(16).padStart(8, '0');

export function graphicsEdges(fetch) {
    const windows = graphicsWindows.map(([name, start, end]) => {
        const edges = [];
        for (let site = start; site < end; site += 4) {
            const word = fetch(site);
            const op = word >>> 26;
            if (op === 2 || op === 3) {
                const target = (((site + 4) & 0xf0000000) | ((word & 0x03ffffff) << 2)) >>> 0;
                if (op === 3 || target < start || target >= end)
                    edges.push({site: hex(site), delay: hex(site + 4), kind: op === 3 ? 'jal' : 'j', target: hex(target)});
            } else if (op === 0 && (word & 63) === 9) {
                edges.push({site: hex(site), delay: hex(site + 4), kind: 'jalr', sourceRegister: (word >>> 21) & 31});
            }
        }
        return {name, start: hex(start), endExclusive: hex(end), edges};
    });
    const admission = [
        ['entry', 0x088ae324, 11],
        ['peerTable', 0x0889c9a4, 10],
    ].map(([name, site, expectedOp]) => {
        const word = fetch(site);
        return {name, site: hex(site), expectedCompareToFour: word >>> 26 === expectedOp && (word & 65535) === 4};
    });
    return {evidence: 'static instruction encodings; reachability and effective targets unverified', windows, admission};
}

if (process.argv[1] && import.meta.url === pathToFileURL(process.argv[1]).href) {
    const args = process.argv.slice(2);
    if (args.length !== 2)
        throw Error('Usage: replay.mjs ELF LOBBY or replay.mjs --graphics ELF');
    if (args[0] === '--graphics')
        console.log(JSON.stringify(graphicsEdges(image(readFileSync(args[1]))), null, 2));
    else
        console.log(replay(readFileSync(args[0]), readFileSync(args[1])));
}
