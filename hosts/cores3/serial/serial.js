import { watch } from "../gpio/native/poll.js";

function bytes(value) {
  if (value instanceof ArrayBuffer) return new Uint8Array(value);
  if (!ArrayBuffer.isView(value)) throw new TypeError("expected buffer");
  return new Uint8Array(value.buffer, value.byteOffset, value.byteLength);
}

export default class Serial {
  #io;
  #format;
  #unwatch;
  #notify = true;

  constructor({transmit, receive, baud, port = 2, format = "buffer", target, onReadable, onWritable,
               dataBits = 8, stopBits = 1, parity = "none", flowControl = "none"}) {
    if (port !== 2 || dataBits !== 8 || stopBits !== 1 || parity !== "none" || flowControl !== "none")
      throw new RangeError("UART2 8N1 only");
    for (const fn of [onReadable, onWritable])
      if (fn !== undefined && typeof fn !== "function") throw new TypeError("invalid callback");
    this.target = target;
    this.format = format;
    this.#io = globalThis.__pin(2, transmit, receive, baud, 0);
    if (onReadable || onWritable) this.#unwatch = watch(() => {
      const count = this.#io(2) & 65535;
      if (count) onReadable?.call(this, count);
      if (this.#io && this.#notify && onWritable && (this.#io(2) & 65536)) {
        this.#notify = false;
        onWritable.call(this, 128);
      }
    });
  }
  get format() { return this.#format; }
  set format(value) {
    if (value !== "buffer" && value !== "number") throw new RangeError("invalid format");
    this.#format = value;
  }
  read(destination) {
    if (!this.#io) throw new SyntaxError("closed Serial");
    const available = this.#io(2) & 65535;
    if (!available) return;
    const number = this.#format === "number";
    const view = !number && destination !== undefined && typeof destination !== "number" ?
      bytes(destination) : undefined;
    const length = number ? 1 : view?.byteLength ?? destination ?? available;
    if (!Number.isInteger(length) || length < 1) throw new RangeError("invalid read length");
    const data = new Uint8Array(Math.min(length, available));
    const count = this.#io(0, data.buffer);
    if (!count) return;
    if (number) return data[0];
    if (!view) return count === data.length ? data.buffer : data.buffer.slice(0, count);
    view.set(data.subarray(0, count));
    return count;
  }
  write(value) {
    if (!this.#io) throw new SyntaxError("closed Serial");
    const data = this.#format === "number" ? Uint8Array.of(value) : bytes(value);
    if (!data.length || data.length > 128) throw new RangeError("invalid UART write length");
    this.#io(1, data.slice().buffer);
    this.#notify = true;
  }
  close() {
    this.#unwatch?.();
    this.#unwatch = undefined;
    this.#io?.();
    this.#io = undefined;
  }
}
