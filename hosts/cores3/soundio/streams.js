const owners = [null, null];
const poll = Symbol();
function checkLength(n) {
  if (!Number.isInteger(n) || n <= 0 || n % 4) throw RangeError("whole stereo frames required");
}
function bytes(source) {
  if (source instanceof ArrayBuffer) source = new Uint8Array(source);
  if (!ArrayBuffer.isView(source)) throw TypeError("byte buffer required");
  checkLength(source.byteLength);
  return new Uint8Array(source.buffer, source.byteOffset, source.byteLength);
}

class Stream {
  #input;
  #callback;
  #started = false;
  #credit = 0;

  constructor(input, options = {}) {
    const {format="buffer", audioType="LPCM", bitsPerSample=16, sampleRate=48000, channels=2, target} = options;
    if (bitsPerSample !== 16 || sampleRate !== 48000 || channels !== 2 || audioType !== "LPCM" || format !== "buffer")
      throw RangeError("unsupported audio profile");
    this.#callback = input ? options.onReadable : options.onWritable;
    if (this.#callback != null && typeof this.#callback !== "function") throw TypeError("callback");
    if (target !== undefined) this.target = target;
    this.#input = input;
    if (owners[+input]) throw RangeError("audio direction busy");
    globalThis.__audioReserve(input, true);
    owners[+input] = this;
  }
  check() {
    if (owners[+this.#input] !== this) throw SyntaxError("closed audio");
  }
  get format() { this.check(); return "buffer"; }
  set format(value) { this.check(); if (value !== "buffer") throw RangeError("format"); }
  get audioType() { this.check(); return "LPCM"; }
  get bitsPerSample() { this.check(); return 16; }
  get sampleRate() { this.check(); return 48000; }
  get channels() { this.check(); return 2; }
  start() {
    this.check();
    if (this.#started) return;
    globalThis.__audioEnable(this.#input,true,false);
    this.#credit = 0;
    this.#started = true;
  }
  stop(options = {}) {
    const flush = !!options.flush;
    this.check();
    globalThis.__audioEnable(this.#input,false,flush);
    this.#started = false;
  }
  close() {
    if (!owners.includes(this)) return;
    globalThis.__audioReserve(this.#input,false);
    owners[+this.#input] = null;
    this.#started = false;
    this.#callback = undefined;
  }
  consume(destination) {
    this.check();
    if (!this.#input) throw SyntaxError("input only");
    const into = destination !== undefined && typeof destination !== "number" ? bytes(destination) : undefined;
    const count = into ? into.length : destination;
    if (count !== undefined) checkLength(count);
    const available = globalThis.__audioAvailable();
    if (!available) return;
    const length = count ?? available;
    if (length > available) throw RangeError("exceeds available input");
    const part = globalThis.__audioPull(length);
    if (!into) return part;
    into.set(new Uint8Array(part));
    return length;
  }
  stage(source) {
    this.check();
    if (this.#input) throw SyntaxError("output only");
    const data = bytes(source);
    const free = globalThis.__audioReady();
    if (data.length > free) throw RangeError("would block");
    const whole = !data.byteOffset && data.length === data.buffer.byteLength;
    globalThis.__audioPush(whole ? data.buffer : data.slice().buffer);
    this.#credit = Math.max(0, this.#credit - data.length);
  }
  [poll]() {
    if (!this.#started || !this.#callback) return;
    const count = this.#input ? globalThis.__audioAvailable() : globalThis.__audioReady();
    if (!count || (!this.#input && count <= this.#credit)) return;
    this.#credit = count;
    this.#callback.call(this, count, count / 4);
  }
}
export class AudioIn extends Stream {
  constructor(options) { super(true,options); }
  read(destination) { return this.consume(destination); }
}
export class AudioOut extends Stream {
  #volume = 1;
  constructor(options) { super(false,options); }
  write(source) { this.stage(source); }
  get volume() { this.check(); return this.#volume; }
  set volume(v) {
    this.check();
    if (!Number.isFinite(v) || v < 0 || v > 1) throw RangeError("volume");
    globalThis.__audioVolume(v);
    this.#volume = v;
  }
}
let busy = false;
globalThis.__audioDispatch = function(mask = 3) {
  if (busy) return;
  busy = true;
  try {
    const [out, input] = owners;
    try { if (mask & 1) input?.[poll](); } finally { if (mask & 2) out?.[poll](); }
  } finally { busy = false; }
};
