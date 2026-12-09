// The synthesizer's voices as an AudioWorklet: plat/synth's C (synth.wasm, given as processorOptions.module), so
// the page sounds as the Mac does, and the extensions' audio streams mixed in. A message is [voice, its DevVoices'
// bytes] (wasm.mjs's VOICE_BYTES), { stream }: a stream's spec, played by wasm.mjs's stream, or one of wasm.mjs's
// synth_ imports': { heard, memory, at } where in the program's memory to write the voice's frame and whether it
// sounds after each render, { close }, { seek, frame }, { sample, frames, bits, channels }.
import { stream } from './wasm.mjs';

const clip = (v) => Math.max(-1, Math.min(1, v));

class Synth extends AudioWorkletProcessor {
  constructor({ processorOptions: { module } }) {
    super();
    this.ex = new WebAssembly.Instance(module).exports;
    this.in = this.ex.worklet_init(sampleRate);
    this.streams = [];
    this.heard = new Map(); // voice: [the program's memory, the address]
    this.samples = new Map(); // id: its frames' address
    this.port.onmessage = ({ data }) => {
      if (Array.isArray(data)) {
        const [voice, bytes] = data;
        new Uint8Array(this.ex.memory.buffer, this.in, bytes.length).set(bytes);
        this.ex.worklet_voice(voice);
      } else if ('stream' in data) this.streams.push(stream(data.stream));
      else if ('heard' in data) this.heard.set(data.heard, [data.memory, data.at]);
      else if ('close' in data) this.ex.worklet_voice_close(data.close);
      else if ('seek' in data) this.ex.worklet_voice_seek(data.seek, data.frame);
      else if ('sample' in data) this.sample(data);
    };
  }

  // the frames copied into the module's memory, those it had given back
  sample({ sample, frames, bits, channels }) {
    const at = frames ? this.ex.worklet_take(frames.length) : 0;
    if (at) new Uint8Array(this.ex.memory.buffer, at, frames.length).set(frames);
    if (frames && !(at && this.ex.worklet_sample(sample, at, frames.length, bits, channels))) {
      console.error(`sample ${sample}: no memory for ${frames.length} bytes`);
      if (at) this.ex.worklet_give(at);
      return;
    }
    if (!frames) this.ex.worklet_sample(sample, 0, 0, 0, 0);
    if (this.samples.has(sample)) this.ex.worklet_give(this.samples.get(sample));
    if (at) this.samples.set(sample, at);
    else this.samples.delete(sample);
  }

  // the frames are a left sample then a right, each stream's added; an output of one channel is their mean. A
  // stream that traps is dropped, not the voices with it.
  process(inputs, [[left, right]]) {
    const at = this.ex.worklet_render(left.length);
    for (const [voice, [memory, where]] of this.heard) {
      const u32 = new Uint32Array(memory.buffer, where, 2);
      u32[0] = this.ex.worklet_voice_at(voice);
      u32[1] = this.ex.worklet_voice_sounding(voice);
    }
    if (this.mixed?.length !== left.length * 2) this.mixed = new Float32Array(left.length * 2);
    const mixed = this.mixed;
    mixed.set(new Int16Array(this.ex.memory.buffer, at, left.length * 2));
    for (let s = this.streams.length - 1; s >= 0; s--) {
      try {
        const samples = this.streams[s](left.length);
        for (let i = 0; i < mixed.length; i++) mixed[i] += samples[i];
      } catch (e) {
        console.error('audio stream dropped:', e);
        this.streams.splice(s, 1);
      }
    }
    for (let i = 0; i < left.length; i++) {
      const l = clip(mixed[i * 2] / 32768), r = clip(mixed[i * 2 + 1] / 32768);
      if (right) [left[i], right[i]] = [l, r];
      else left[i] = (l + r) / 2;
    }
    return true;
  }
}
registerProcessor('synth', Synth);
