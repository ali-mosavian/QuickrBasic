// node tools/wasm/hid_test.mjs MODULE.wasm: hid.qbx over the page's input, a key held through more repeats than the ring
// holds, while the run looks away, and a second key down and up: every event in order, the key's release at the
// end too. Port 60h's 32 bytes dropped what came after them: a key held for good.
import { spawnSync } from 'node:child_process';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { usage } from '../../src/plat/wasm/web/input.mjs';
import { INPUT_KIND as K } from '../../src/plat/wasm/web/wasm.mjs';

const REPEATS = 600;
const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'hid-'));
const bas = path.join(dir, 'HELD.BAS');
// the modules it imports, beside it: the module sees no BASICLIB
fs.copyFileSync(new URL('../../stdlib/time.bas', import.meta.url), path.join(dir, 'time.bas'));
fs.copyFileSync(new URL('../../build/web/lib/hid.qbx', import.meta.url), path.join(dir, 'hid.qbx'));
fs.writeFileSync(bas, `option dialect quickr
import hid
import time
from hid import HidEvent
var log = ""
var repeats = 0
var e as HidEvent
hid.update()
time.sleep(0.5) ' the events come meanwhile, more than the ring holds
let start = time.ticks()
while time.ticks() - start < 5 and hid.key_released(hid.KEY_LEFT_ARROW) = 0
    hid.update()
    while hid.poll(e) > 0
        if e.kind = hid.EVENT_KEY_REPEAT then
            repeats += 1
        else
            log += f"{e.kind} {e.code},"
        end if
    wend
wend
print repeats; " "; log; hid.key_down(hid.KEY_LEFT_ARROW)
`);
const left = usage('ArrowLeft'), space = usage('Space');
const events = [[K.KEY_DOWN, left], ...Array(REPEATS).fill([K.KEY_REPEAT, left]), [K.KEY_DOWN, space],
  [K.KEY_UP, space], [K.KEY_UP, left]];
const QB_INPUT = events.map(([k, c]) => `${k.toString(16)}:${c.toString(16)}`).join(',');
const run = fileURLToPath(new URL('./run.mjs', import.meta.url));
const r = spawnSync('node', [run, process.argv[2], bas], { env: { ...process.env, QB_INPUT }, timeout: 20000 });
fs.rmSync(dir, { recursive: true });
const out = r.stdout.toString().trim();
const want = `${REPEATS} 1 80,1 44,2 44,2 80,0`;
const ok = out === want && left === 0x50 && space === 0x2C;
console.log(ok ? 'hid ok' : `FAIL out ${JSON.stringify(out)}, want ${JSON.stringify(want)}`);
process.exit(ok ? 0 : 1);
