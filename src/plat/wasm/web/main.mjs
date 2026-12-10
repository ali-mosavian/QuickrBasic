// The page: the IDE's screen on a canvas, the keyboard and the speaker. The module runs in a worker
// (worker.mjs); this thread is its VGA card and its interrupts: it renders the screen from the
// shared memory in an instance of its own, ORs in the tick, types the keys.
import { gpu as newGpu } from './gpu.mjs';
import { biosKey, scanCode, shiftFlags } from './keys.mjs';
import { notches, typed, usage, Pads } from './input.mjs';
import { uploadAs } from './upload.mjs';
import { memory as newMemory, Irq, sidecar, ticker, EVENT, INPUT_KIND, MUSIC_HZ, AUDIO_RATE } from './wasm.mjs';

const BLINK_MS = 267;
const DEMOS = ['WELCOME.BAS', 'GORILLA.BAS', 'NIBBLES.BAS', 'MOTHLITE.BAS', 'RUSTLINE.BAS', 'CHARLIE.BAS',
  'GFXDEMO.BAS', 'CUBE.BAS', 'ORBITS.BAS', 'PLASMA.BAS', 'TUNNEL.BAS', 'SPARKS.BAS', 'ISLES.BAS',
  'TEMPLE.BAS'];
// F1's help file and a game's pictures, beside the programs, as on DOS
const SUPPORT = ['BASIC.HLP', 'demos/CHARLIE.DAT'];
// the native modules that ship, in lib/ beside the interpreter (C:\)
const LIB = ['lib/gfx.qbx', 'lib/hid.qbx'];
const STORE = 'qb:'; // localStorage: STORE + path -> the file in base64

const canvas = document.getElementById('screen');
const status = document.getElementById('status');
const ctx = canvas.getContext('2d');

if (!crossOriginIsolated) {
  status.textContent = 'Loading…';
  throw new Error('not cross-origin isolated yet: coi.js reloads the page');
}

const b64 = (bytes) => btoa(String.fromCharCode(...bytes));
const unb64 = (text) => Uint8Array.from(atob(text), (c) => c.charCodeAt(0));

// The files: the demos, then what the visitor saved or uploaded (theirs win).
async function files() {
  const out = new Map();
  // [where from, the path in the file system]: a demo's modules sit in a folder beside it, listed in demos/MODULES
  const wanted = [...DEMOS.map((n) => [`demos/${n}`, `/${n}`]), ...SUPPORT.map((s) => [s, '/' + s.split('/').pop()]),
    ...LIB.map((s) => [s, `/${s}`])];
  // Quickr's library in /lib, beside the interpreter (C:\BASIC.EXE), listed in lib/MODULES
  for (const list of ['demos', 'lib']) {
    try {
      const r = await fetch(`${list}/MODULES`);
      const at = list === 'lib' ? '/lib/' : '/';
      if (r.ok) for (const m of (await r.text()).split('\n').filter(Boolean)) wanted.push([`${list}/${m}`, at + m]);
    } catch (e) {
      console.error(`no list of ${list}' modules:`, e);
    }
  }
  await Promise.all(wanted.map(async ([src, path]) => {
    try { // a file that will not load is not worth the page
      const r = await fetch(src);
      if (r.ok) out.set(path, new Uint8Array(await r.arrayBuffer()));
    } catch (e) {
      console.error(`no ${path}:`, e);
    }
  }));
  for (let i = 0; i < localStorage.length; i++) {
    const k = localStorage.key(i);
    if (k.startsWith(STORE)) out.set(k.slice(STORE.length), unb64(localStorage.getItem(k)));
  }
  return [...out];
}

function keep(path, bytes) {
  try {
    if (bytes) localStorage.setItem(STORE + path, b64(bytes));
    else localStorage.removeItem(STORE + path);
  } catch (e) {
    status.textContent = `Not kept: ${path} (${e.message})`;
  }
}

// The speaker: a square wave, from the first key or click (a browser wants a gesture first). The
// synthesizer's voices and the extensions' audio streams: an AudioWorklet (synth.mjs), at the rate
// the module was told (AUDIO_RATE); those sent before it is ready wait for it, and its samples before a sound too.
let audio, osc, gain, synth;
const waiting = [];
const synthModule = WebAssembly.compileStreaming(fetch('synth.wasm'));
function wake() {
  if (!audio) {
    audio = new AudioContext({ sampleRate: AUDIO_RATE });
    osc = audio.createOscillator();
    gain = audio.createGain();
    gain.gain.value = 0;
    osc.type = 'square';
    osc.connect(gain).connect(audio.destination);
    osc.start();
    Promise.all([synthModule, audio.audioWorklet.addModule('synth.mjs')]).then(([module]) => {
      synth = new AudioWorkletNode(audio, 'synth', { outputChannelCount: [2], processorOptions: { module } });
      synth.connect(audio.destination);
      for (const m of [...streams.splice(0), ...waiting.splice(0)]) tell(m);
    }).catch((e) => console.error('no synthesizer:', e));
  }
  if (audio.state !== 'running') audio.resume().catch(() => {});
}
function voice(n, bytes) {
  if (audio) tell([n, bytes]);
}
function tell(m) {
  if (synth) synth.port.postMessage(m, m.frames ? [m.frames.buffer] : []);
  else waiting.push(m);
}
const streams = [];
function stream(spec) {
  if (synth) synth.port.postMessage({ stream: spec });
  else streams.push({ stream: spec });
}
function tone(hz) {
  if (!audio) return;
  const t = audio.currentTime;
  gain.gain.setTargetAtTime(hz ? 0.05 : 0, t, 0.002);
  if (hz) osc.frequency.setValueAtTime(hz, t);
}

// ?open=NAME opens a file, ?run=NAME opens and runs it.
const params = new URLSearchParams(location.search);
const run = params.get('run');
const open = run ?? params.get('open') ?? 'WELCOME.BAS';
const F5 = 0x3f00;
let begun = !run; // ?run= waits for a key or click, a browser's leave to sound: its title would be silent
const module = await WebAssembly.compileStreaming(fetch('ide.wasm'));
const memory = newMemory();
// The GPU gfx plays its lists on (gpu.mjs), the module's counters of them: none, ?gfx=soft.
const gpu = params.get('gfx') === 'soft' ? null : newGpu(memory, new Int32Array(new SharedArrayBuffer(8)));
const worker = new Worker(new URL('./worker.mjs', import.meta.url), { type: 'module' });
let irq, display, pads;

worker.onmessage = ({ data }) => {
  if ('irq' in data) {
    irq = new Irq(memory, data.irq, data.scans, data.display, data.events, data.input);
    pads = new Pads(irq);
    resized();
    // a hidden page draws nothing: its retraces from a timer, so a program waiting for one goes on
    setInterval(() => document.hidden && irq.frame(), 1000 / 60);
    display = sidecar(module, memory, tone, voice);
    window.quickr = { display, irq, memory, gpu }; // for a look from the console, and the tests
    setInterval(ticker(irq, display), 1000 / MUSIC_HZ);
    requestAnimationFrame(draw);
    status.textContent = '';
  } else if ('list' in data) {
    gpu.play(data.list);
  } else if ('read' in data) {
    gpu.read(...data.read);
  } else if ('gpu' in data) {
    if (data.gpu) gpu.open(data.gpu.w, data.gpu.h);
    else gpu.close();
  } else if ('gpuHidden' in data) {
    gpu.hidden = data.gpuHidden; // the text screen shown in its place
  } else if ('fullscreen' in data) {
    fullscreen(data.fullscreen);
  } else if ('file' in data) {
    keep(data.file, data.bytes);
  } else if ('tone' in data) {
    tone(data.tone);
  } else if ('voice' in data) {
    voice(data.voice, data.bytes);
  } else if ('synth' in data) {
    tell(data.synth);
  } else if ('audio' in data) {
    stream(data.audio);
  } else if ('out' in data) {
    console.log(data.out);
  } else if ('exit' in data) {
    tone(0);
    status.textContent = 'QuickrBasic ended. Reload the page to start it again.';
  } else if ('error' in data) {
    status.textContent = 'QuickrBasic stopped: ' + data.error.split('\n')[0];
    console.error(data.error);
  }
};
worker.onerror = (e) => {
  status.textContent = 'QuickrBasic did not start: ' + e.message;
  console.error(e);
};
worker.postMessage({ module, memory, args: open, files: await files(), gpu: gpu?.sync });

let image, cell = 16;
let onGpu = false; // the canvas has the GPU's frame: drawn again only when it shows another

// The pointer's cell and pixel: the canvas is scaled to fit (object-fit: contain), so the screen's
// own pixels are found first. A text mode's pixel is the cell's times 8 (INT 33h's); a graphics
// mode's cell is 8 wide and as high as its height has it.
let buttons = 0;
function point(e) {
  if (!irq) return;
  const r = canvas.getBoundingClientRect();
  const scale = Math.min(r.width / canvas.width, r.height / canvas.height);
  const clamp = (v, n) => Math.max(0, Math.min(n - 1, Math.floor(v)));
  const x = clamp((e.clientX - r.left - (r.width - canvas.width * scale) / 2) / scale, canvas.width);
  const y = clamp((e.clientY - r.top - (r.height - canvas.height * scale) / 2) / scale, canvas.height);
  const cellW = cell ? 9 : 8; // a text cell is 9 dots wide (view.h)
  const cellH = cell || (canvas.height >= 480 ? 16 : canvas.height >= 350 ? 14 : 8);
  const row = Math.floor(y / cellH), col = Math.floor(x / cellW);
  irq.mouse(row, col, cell ? col * 8 : x, cell ? row * 8 : y, buttons);
  irq.point(x, y, e.buttons);
}
const BUTTON = [1, 4, 2]; // the browser's left, middle, right: INT 33h's bits
canvas.addEventListener('pointermove', point);
canvas.addEventListener('pointerdown', (e) => {
  buttons |= BUTTON[e.button] ?? 0;
  canvas.setPointerCapture(e.pointerId);
  point(e);
});
canvas.addEventListener('pointerup', (e) => {
  buttons &= ~(BUTTON[e.button] ?? 0);
  point(e);
});
canvas.addEventListener('contextmenu', (e) => e.preventDefault());
canvas.addEventListener('wheel', (e) => irq?.put(INPUT_KIND.WHEEL, { value: notches(e) }), { passive: true });
function draw(now) {
  const played = gpu?.showing && !gpu.hidden;
  const at = played ? 0 : display.frame(Math.floor(now / BLINK_MS) % 2 === 0 ? 1 : 0);
  const [w, h, cellH] = played ? [gpu.w, gpu.h, 0] : new Uint32Array(memory.buffer, at, 3);
  cell = cellH;
  if (curtain && hidden(now, w, h)) return requestAnimationFrame(draw);
  canvas.style.cursor = cell ? '' : 'none'; // a graphics mode's program draws its own (PEN)
  const sized = canvas.width !== w || canvas.height !== h || !image;
  if (sized) {
    canvas.width = w;
    canvas.height = h;
    image = ctx.createImageData(w, h);
  }
  if (played) {
    if (gpu.present(sized || !onGpu)) ctx.drawImage(gpu.canvas, 0, 0);
  } else {
    image.data.set(new Uint8Array(memory.buffer, at + 16, w * h * 4));
    ctx.putImageData(image, 0, 0);
  }
  onGpu = played;
  irq.frame(now);
  pads.look(navigator.getGamepads?.() ?? []);
  irq.flush();
  requestAnimationFrame(draw);
}

// Full screen as gfx asks: the Fullscreen API's, which takes a click or a key, so at the next.
let fullAsked = false;
function fullscreen(on) {
  fullAsked = on;
  if (!on && document.fullscreenElement) document.exitFullscreen();
}
function gesture() {
  if (fullAsked && !document.fullscreenElement) canvas.requestFullscreen().catch(() => {});
  fullAsked = false;
}

// The screen's pixels, gfx's one mode, and the canvas's as shown: a RESIZED for gfx's poll.
function resized() {
  if (!irq) return;
  const dpr = devicePixelRatio, r = canvas.getBoundingClientRect();
  const scale = Math.min(r.width / canvas.width, r.height / canvas.height) * dpr;
  irq.screen(Math.round(screen.width * dpr), Math.round(screen.height * dpr));
  irq.event(EVENT.RESIZED, { w: Math.round(canvas.width * scale), h: Math.round(canvas.height * scale) });
}
addEventListener('resize', resized);
document.addEventListener('fullscreenchange', resized);
addEventListener('focus', () => irq?.event(EVENT.FOCUS, { focused: true }));

// ?run='s program, started at the first key or click: true as it starts.
function begin() {
  if (begun) return false;
  begun = true;
  curtain = performance.now() + CURTAIN_MS;
  irq.type(F5);
  return true;
}

// ?run= shows the program alone, never the IDE it starts in: the canvas stays black, asking for the key or click,
// until the program has changed the screen's mode, or CURTAIN_MS after its start for one that keeps the IDE's.
const CURTAIN_MS = 1000;
let curtain = run ? Infinity : 0, ide;
function hidden(now, w, h) {
  ide ??= `${w}x${h}`;
  if (begun && (now > curtain || ide !== `${w}x${h}`)) return !!(curtain = 0);
  onGpu = false;
  ctx.fillStyle = '#000';
  ctx.fillRect(0, 0, canvas.width, canvas.height);
  if (!begun) {
    ctx.fillStyle = '#aaa';
    ctx.font = '16px monospace';
    ctx.textAlign = 'center';
    ctx.fillText('Click or press a key to start', canvas.width / 2, canvas.height / 2);
  }
  return true;
}

// The keys down, by scan code: port 60h's bytes as each goes down and comes up. By USB usage, input's.
const held = new Set(), places = new Set();
function release(code) {
  if (held.delete(code)) irq.scan(code | 0x80);
}
function lift(place) {
  if (places.delete(place)) irq.put(INPUT_KIND.KEY_UP, { code: place });
}
addEventListener('keydown', (e) => {
  wake();
  gesture();
  if (!irq || e.metaKey) return;
  if (begin()) return e.preventDefault();
  irq.shift = shiftFlags(e);
  held.add(scanCode(e));
  irq.scan(scanCode(e));
  const place = usage(e.code);
  if (place) irq.put(e.repeat ? INPUT_KIND.KEY_REPEAT : INPUT_KIND.KEY_DOWN, { code: place });
  if (place) places.add(place);
  if (typed(e)) irq.put(INPUT_KIND.TEXT, { code: typed(e) });
  if (e.ctrlKey && (e.code === 'Pause' || e.code === 'Cancel' || e.code === 'KeyC')) irq.raise(4);
  const key = e.ctrlKey && (e.code === 'Pause' || e.code === 'Cancel') ? 0 : biosKey(e);
  e.preventDefault();
  if (key !== null) irq.type(key);
});
// The IDE sees Alt by polling the shift flags: a tap's release waits a little, so the poll sees it.
const ALT_TAP_MS = 60;
addEventListener('keyup', (e) => {
  if (!irq) return;
  e.preventDefault();
  release(scanCode(e));
  lift(usage(e.code));
  if (e.key === 'Alt') setTimeout(() => (irq.shift = shiftFlags(e)), ALT_TAP_MS);
  else irq.shift = shiftFlags(e);
});
addEventListener('blur', () => {
  if (!irq) return;
  irq.event(EVENT.FOCUS, { focused: false });
  irq.shift = 0;
  for (const code of [...held]) release(code); // no key comes up for a page that lost the keyboard
  for (const place of [...places]) lift(place);
});
addEventListener('pointerdown', () => {
  wake();
  gesture();
  if (irq) begin();
});

// An upload is kept, and the IDE starts again: with it open, unless it is a native module (uploadAs).
document.getElementById('upload').addEventListener('change', async (e) => {
  const f = e.target.files[0];
  if (!f) return;
  const { path, open } = uploadAs(f.name);
  keep(path, new Uint8Array(await f.arrayBuffer()));
  if (open) location.search = '?open=' + encodeURIComponent(path.slice(1));
  else location.reload();
});
