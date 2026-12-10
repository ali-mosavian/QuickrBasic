// The page's keys, wheel and gamepads as input's events (plat/pinp.h): a key by its USB usage, a pad
// by its Gamepad API index, its buttons and axes SDL's standard gamepad's.
import { INPUT_KIND as K } from './wasm.mjs';

// KeyboardEvent.code by USB usage, from 4; '' a usage the page has no code of its own for.
const PLACES = [
  ...[...'ABCDEFGHIJKLMNOPQRSTUVWXYZ'].map((c) => 'Key' + c),
  ...[...'1234567890'].map((d) => 'Digit' + d),
  'Enter', 'Escape', 'Backspace', 'Tab', 'Space', 'Minus', 'Equal', 'BracketLeft', 'BracketRight', 'Backslash',
  '', 'Semicolon', 'Quote', 'Backquote', 'Comma', 'Period', 'Slash', 'CapsLock',
  ...Array.from({ length: 12 }, (_, i) => 'F' + (i + 1)),
  'PrintScreen', 'ScrollLock', 'Pause', 'Insert', 'Home', 'PageUp', 'Delete', 'End', 'PageDown',
  'ArrowRight', 'ArrowLeft', 'ArrowDown', 'ArrowUp', 'NumLock', 'NumpadDivide', 'NumpadMultiply',
  'NumpadSubtract', 'NumpadAdd', 'NumpadEnter', ...[...'1234567890'].map((d) => 'Numpad' + d), 'NumpadDecimal',
  'IntlBackslash', 'ContextMenu',
];
const MODIFIERS = ['ControlLeft', 'ShiftLeft', 'AltLeft', 'MetaLeft', 'ControlRight', 'ShiftRight', 'AltRight',
  'MetaRight'];
const USAGE = new Map([
  ...PLACES.map((code, i) => [code, 4 + i]),
  ...MODIFIERS.map((code, i) => [code, 224 + i]),
]);
USAGE.delete('');

// A key's USB usage by its KeyboardEvent.code; 0 none.
export const usage = (code) => USAGE.get(code) ?? 0;

// The character a keydown types, ASCII's printable ones; 0 none, with Ctrl, Alt or Meta too.
export function typed(e) {
  if (e.ctrlKey || e.altKey || e.metaKey || e.key.length !== 1) return 0;
  const c = e.key.charCodeAt(0);
  return c >= 0x20 && c < 0x7F ? c : 0;
}

// A wheel event's notches, up positive: a line's 1/3 of one, a pixel's 1/100.
export const notches = (e) => -e.deltaY / (e.deltaMode === 1 ? 3 : e.deltaMode === 2 ? 1 : 100);

// SDL's gamepad buttons by the standard mapping's: a, b, x, y, back, guide, start, the sticks, the
// shoulders, the pad's up, down, left and right.
const BUTTONS = [0, 1, 2, 3, 8, 16, 9, 10, 11, 4, 5, 12, 13, 14, 15];
const STICKS = 4, LEFT_TRIGGER = 6, RIGHT_TRIGGER = 7;

// Each standard gamepad's changes since the last look as irq's input events: each frame.
export class Pads {
  constructor(irq) {
    this.irq = irq;
    this.seen = new Map(); // index -> { buttons, axes } last put
  }

  look(gamepads) {
    const now = new Map();
    for (const g of gamepads)
      if (g?.connected && g.mapping === 'standard') now.set(g.index, g);
    for (const pad of this.seen.keys())
      if (!now.has(pad)) {
        this.seen.delete(pad);
        this.irq.put(K.PAD_REMOVED, { pad });
      }
    for (const [pad, g] of now) {
      if (!this.seen.has(pad)) {
        this.seen.set(pad, { buttons: BUTTONS.map(() => false), axes: [0, 0, 0, 0, 0, 0] });
        this.irq.put(K.PAD_ADDED, { pad });
      }
      const was = this.seen.get(pad);
      BUTTONS.forEach((b, code) => {
        const down = !!g.buttons[b]?.pressed;
        if (down !== was.buttons[code]) this.irq.put(down ? K.PAD_DOWN : K.PAD_UP, { pad, code });
        was.buttons[code] = down;
      });
      const axes = [...g.axes.slice(0, STICKS), g.buttons[LEFT_TRIGGER]?.value ?? 0,
        g.buttons[RIGHT_TRIGGER]?.value ?? 0];
      axes.forEach((value, code) => {
        if (value !== was.axes[code]) this.irq.put(K.AXIS, { pad, code, value });
        was.axes[code] = value;
      });
    }
  }
}
