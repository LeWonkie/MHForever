import { createHash } from 'node:crypto';
import { readFileSync } from 'node:fs';
import { pathToFileURL } from 'node:url';

const images = new Map([
    ['4fbd9cc6a420c7c9d9ff3c8ed205ac57d07a054546a8c96f4dc009189d6ac3d8', ['lobby_task', 0xa2880]],
    ['a33f5467105de0e1dcbc2d45a85393016748e61c0a109ba3cc561047b8dfc0f3', ['game_task', 0x157ed4]],
]);
const globals = new Map([[0x089cc438, 'GameSys'], [0x09a4f0c4, 'PlayerManager']]);
// The 64-byte MWo3 header is mapped at load_address, ahead of the first instruction.
const headerSize = 64;
const base = 0x09a5f200 + headerSize;
const hex = n => '0x' + n.toString(16).padStart(8, '0');
const op = w => w >>> 26;
const rs = w => (w >>> 21) & 31;
const rt = w => (w >>> 16) & 31;
const imm = w => (w << 16) >> 16;

// Follow a verified LUI/LW pair through a short straight-line window. Stop on
// unmodelled instructions (including calls and branches), or kill overwritten values.
function slotUses(word, begin, end, manager) {
    const values = new Map([[manager, {kind: 'manager'}]]);
    const hits = [];
    for (let k = begin; k < Math.min(end, begin + 20); ++k) {
        const w = word(k), rd = (w >>> 11) & 31;
        const a = values.get(rs(w)), b = values.get(rt(w));
        let dest, value;
        if (op(w) === 35 || op(w) === 43) {
            const off = imm(w);
            if (a?.kind === 'manager' && off >= 12 && off <= 32 && off % 4 === 0) {
                hits.push({pc: hex(base + 4*k), operation: op(w) === 35 ? 'read' :
                    rt(w) === 0 ? 'clear' : 'write', slot: (off - 12) / 4});
            } else if (a?.kind === 'indexed' && off === 12) {
                hits.push({pc: hex(base + 4*k), operation: op(w) === 35 ? 'read' :
                    rt(w) === 0 ? 'clear' : 'write', indexAtShift: a.index});
            }
            if (op(w) === 43) continue;
            dest = rt(w);
        } else if (op(w) === 0 && (w & 63) === 0 && !rs(w)) {
            dest = rd;
            if (((w >>> 6) & 31) === 2 && rt(w)) value = {kind: 'scaled', index: rt(w)};
        } else if (op(w) === 0 && (w & 63) === 33) {
            dest = rd;
            if (!rs(w) || !rt(w)) value = a ?? b;
            else if (a?.kind === 'manager' && b?.kind === 'scaled') value = {kind: 'indexed', index: b.index};
            else if (b?.kind === 'manager' && a?.kind === 'scaled') value = {kind: 'indexed', index: a.index};
        } else if ([9, 15, 32, 33, 36, 37].includes(op(w))) dest = rt(w);
        else break;
        if (dest && value) values.set(dest, value);
        else values.delete(dest);
    }
    return hits;
}

// Candidate sites only. No raw instruction words or guest data in the output.
export function scan(code) {
    if (code.length % 4) throw Error('unaligned text');
    const sites = [];
    const word = i => code.readUInt32LE(i * 4);
    for (let i = 0; i < code.length / 4; ++i) {
        const w = word(i);
        const pc = base + i * 4;
        if (op(w) === 15 && rt(w)) { // lui followed by lw or addiu, signed low half
            for (let j = i + 1; j <= i + 6 && j * 4 < code.length; ++j) {
                const use = word(j);
                if (rs(use) !== rt(w) || ![35, 9].includes(op(use))) continue;
                const target = globals.get(((w & 65535) * 65536 + imm(use)) >>> 0);
                // A JAL executes its delay instruction before transferring control.
                // A manager load there can be an argument to a resident function,
                // never evidence of straight-line data flow past the call.
                if (target === 'PlayerManager' && op(use) === 35 && rt(use) >= 4 && rt(use) <= 7 &&
                    op(word(j - 1)) === 3) {
                    sites.push({managerLoad: hex(base + j * 4), argument: rt(use) - 4,
                        call: hex(base + (j - 1) * 4), callee: hex((word(j - 1) & 0x03ffffff) * 4)});
                }
                if (target === 'PlayerManager' && j === i + 1 && op(use) === 35 && rt(use)) {
                    const uses = slotUses(word, j + 1, code.length / 4, rt(use));
                    if (uses.length) sites.push({managerLoad: hex(base + j * 4), uses});
                }
                if (target) sites.push({pc: hex(base + j * 4), high: hex(pc), target,
                    access: op(use) === 35 ? 'load' : 'address'});
            }
        }
        // slti[u] with a nearby beq/bne against zero back to the loop.
        if (![10, 11].includes(op(w)) || ![4, 6].includes(imm(w)) || !rt(w)) continue;
        for (let j = i + 1; j <= i + 3 && j * 4 < code.length; ++j) {
            const b = word(j);
            const start = j + 1 + imm(b);
            if (![4, 5].includes(op(b)) || start < 0 || start >= i ||
                !((rs(b) === rt(w) && !rt(b)) || (rt(b) === rt(w) && !rs(b)))) continue;
            const calls = [];
            for (let k = start; k < j; ++k) {
                const v = word(k);
                if (op(v) === 3) calls.push(hex((v & 0x03ffffff) * 4));
            }
            sites.push({pc: hex(pc), bound: imm(w), indexRegister: rs(w), branch: hex(base + j * 4),
                start: hex(base + start * 4), calls});
        }
    }
    return sites;
}

export function audit(file) {
    const sha256 = createHash('sha256').update(file).digest('hex');
    const image = images.get(sha256);
    if (!image) throw Error('Expected an unmodified ULES01213 lobby_task or game_task overlay');
    const [overlay, length] = image;
    return {disc: 'ULES01213', overlay, sha256, candidates: scan(file.subarray(headerSize, headerSize + length))};
}
if (process.argv[1] && import.meta.url === pathToFileURL(process.argv[1]).href) {
    if (!process.argv[2]) throw Error('Supply one or more extracted EU overlay paths');
    console.log(JSON.stringify(process.argv.slice(2).map(p => audit(readFileSync(p))), null, 2));
}
