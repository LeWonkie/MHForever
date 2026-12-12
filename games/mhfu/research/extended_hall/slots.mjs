// Local, offline comparison of debugger snapshots. Never print addresses or guest bytes.
import { readFileSync } from 'node:fs';
import { pathToFileURL } from 'node:url';

const base = 0x08800000;
export function observe(ram) {
    if (ram.length !== 0x1800000) throw Error('Expected [0x08800000, 0x0A000000)');
    function offset(ptr, size) {
        if (ptr % 4 || ptr < base || ptr + size > base + ram.length)
            throw Error('Unmapped or unaligned pointer');
        return ptr - base;
    }
    const sys = offset(ram.readUInt32LE(0x089cc438 - base), 0x29);
    const manager = offset(ram.readUInt32LE(0x09a4f0c4 - base), 0x24);
    const local = ram[sys + 0x28];
    if (local >= 6) throw Error('Unexpected local index');
    const slots = Array.from({length: 6}, (_, i) => {
        const ptr = ram.readUInt32LE(manager + 12 + i * 4);
        if (ptr) offset(ptr, 4);
        return ptr;
    });
    return {local, slots, manager};
}

export function compare(before, after) {
    return {
        local: after.local,
        managerChanged: !!before && before.manager !== after.manager,
        slots: after.slots.map((p, i) => {
            const previous = before?.slots[i];
            const state = !before ? (p ? 'present' : 'empty') :
                previous === p ? (p ? 'same-pointer' : 'empty') :
                !p ? 'cleared' : previous ? 'replaced' : 'appeared';
            return {index: i, state, alias: p !== 0 && after.slots.indexOf(p) !== i};
        }),
    };
}

if (process.argv[1] && import.meta.url === pathToFileURL(process.argv[1]).href) {
    if (process.argv[2] !== 'ULES01213' || !process.argv[3])
        throw Error('Supply ULES01213 and ordered local snapshots');
    let previous;
    for (const path of process.argv.slice(3)) {
        const next = observe(readFileSync(path));
        console.log(JSON.stringify(compare(previous, next)));
        previous = next;
    }
}
