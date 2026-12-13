// Match only structural evidence, never bytes copied from the game.
import {createHash} from 'node:crypto';
import {readFileSync} from 'node:fs';
import {pathToFileURL} from 'node:url';
import {audit} from './audit.mjs';

const hashes = new Map([
    ['04b60ee797bd628faa0525ebd52186fa05967963', 'ULES01213'],
    ['2eeca67c5daa63a7bcfac0d56fc9aa23a090fa5e', 'ULJM05500-FUC'],
]);
const hex = n => '0x' + n.toString(16).padStart(8, '0');

export function inspect(words) {
    // Look for a1 < 6, an index scaled by four, addition of a0, a load
    // of field +12 into v0 and a return. A candidate still needs CFG review.
    let bound = false, scaled, address, load = false, negative = false;
    for (const w of words) {
        const op = w >>> 26, rs = (w >>> 21) & 31, rt = (w >>> 16) & 31;
        const rd = (w >>> 11) & 31, fn = w & 63;
        if (op === 1 && rs === 5 && [0,2].includes(rt)) negative = true;
        if ([10,11].includes(op) && rs === 5 && (w & 65535) === 6 && rt) bound = true;
        if (bound && !op && !fn && !rs && rt === 5 && ((w >>> 6) & 31) === 2 && rd) scaled = rd;
        if (!op && fn === 33 && rd && ((rs === scaled && rt === 4) || (rt === scaled && rs === 4)))
            address = rd;
        if (op === 35 && rs === address && rt === 2 && (w & 65535) === 12) load = true;
        if (!op && fn === 8 && rs === 31) return load ? {negativeGuardCandidate: negative} : null;
        if (op === 3) break;
    }
    return null;
}

export function resident(elf, overlays = []) {
    const disc = hashes.get(createHash('sha1').update(elf).digest('hex'));
    if (!disc) throw Error('Unknown prepared executable');
    if (disc !== 'ULES01213' && overlays.length) throw Error('Do not mix region inputs');
    const sections = [];
    const u32 = i => elf.readUInt32LE(i);
    const table = u32(32), stride = elf.readUInt16LE(46), count = elf.readUInt16LE(48);
    for (let i = 0; i < count; ++i) {
        const p = table + stride*i;
        if (u32(p+4) === 1 && (u32(p+8) & 4))
            sections.push({base:u32(p+12), offset:u32(p+16), size:u32(p+20)});
    }
    const calls = new Map();
    function add(pc, caller) {
        if (!calls.has(pc)) calls.set(pc, new Set());
        calls.get(pc).add(caller);
    }
    for (const s of sections) {
        for (let i = 0; i + 4 <= s.size; i += 4) {
            const w = u32(s.offset + i);
            if ((w >>> 26) === 3) add((w & 0x03ffffff)*4, 'resident:' + hex(s.base+i));
        }
    }
    for (const file of overlays) {
        const {overlay, candidates} = audit(file);
        for (const site of candidates)
            if (site.callee && site.argument === 0) add(Number(site.callee), overlay + ':' + site.call);
    }
    const candidates = [];
    for (const [pc, refs] of calls) {
        const s = sections.find(x => x.base <= pc && pc < x.base + x.size);
        if (!s) continue;
        const words = [];
        for (let i = pc - s.base; i+4 <= s.size && words.length < 24; i += 4)
            words.push(u32(s.offset + i));
        const evidence = inspect(words);
        if (evidence) candidates.push({pc:hex(pc), ...evidence, references:refs.size,
            overlaySites:[...refs].filter(v => !v.startsWith('resident:'))});
    }
    return {disc, candidates};
}

if (process.argv[1] && import.meta.url === pathToFileURL(process.argv[1]).href) {
    if (!process.argv[2]) throw Error('Supply a prepared ELF and optional EU overlay files');
    console.log(JSON.stringify(resident(readFileSync(process.argv[2]),
        process.argv.slice(3).map(p => readFileSync(p))), null, 2));
}
