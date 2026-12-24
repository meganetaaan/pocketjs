import { watch } from "./poll.js";

export default class Digital {
  static Input = 0;
  static InputPullUp = 1;
  static InputPullDown = 2;
  static InputPullUpDown = 3;
  static Output = 8;
  static OutputOpenDrain = 9;
  static Rising = 1;
  static Falling = 2;
  #io;
  #unwatch;
  #invert;

  constructor({pin, mode, initialValue = 0, edge = 0, onReadable, activeLow = false, format = "number", target}) {
    this.format = format;
    this.target = target;
    if (onReadable !== undefined && typeof onReadable !== "function") throw new TypeError("onReadable");
    if (onReadable && !edge) throw new RangeError("missing edge");
    this.#invert = activeLow ? 1 : 0;
    if (activeLow && (edge === 1 || edge === 2)) edge = 3 - edge;
    this.#io = globalThis.__pin(0, pin, mode, edge, (Number(initialValue) ? 1 : 0) ^ this.#invert);
    if (onReadable) this.#unwatch = watch(() => {
      if (this.#io(2)) onReadable.call(this);
    });
  }
  get format() { return "number"; }
  set format(value) {
    if (value !== "number") throw new RangeError("invalid format");
  }
  read() {
    if (!this.#io) throw new SyntaxError("closed Digital");
    return this.#io(0) ^ this.#invert;
  }
  write(value) {
    if (!this.#io) throw new SyntaxError("closed Digital");
    this.#io(1, (Number(value) ? 1 : 0) ^ this.#invert);
  }
  close() {
    this.#unwatch?.();
    this.#unwatch = undefined;
    this.#io?.();
    this.#io = undefined;
  }
}
