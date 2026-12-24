import {drain} from "./timer.js";

const active = new Set();
let dispatching = false;
const advance = Symbol();

// QuickJS-NG lacks the Moddable string helper. This HTTP profile accepts
// ASCII request lines and headers. Bodies are opaque bytes.
function ascii(text) {
  if (/[^\x00-\x7f]/.test(text)) throw RangeError("non-ASCII HTTP metadata");
  return Uint8Array.from(text, c => c.charCodeAt(0)).buffer;
}

globalThis.__k151Dispatch = function dispatch(single = false) {
  if (dispatching) return;
  dispatching = true;
  const shim = !ArrayBuffer.fromString;
  try {
    if (shim) ArrayBuffer.fromString = ascii;
    drain();
    // Move the chosen socket before invoking user code, which may close it.
    for (const socket of [...active]) {
      if (!active.has(socket)) continue;
      active.delete(socket);
      active.add(socket);
      socket[advance]();
      if (single) break;
    }
  } finally {
    if (shim) delete ArrayBuffer.fromString;
    dispatching = false;
  }
};

function view(data) {
  if (data instanceof ArrayBuffer) return new Uint8Array(data);
  if (!ArrayBuffer.isView(data)) throw TypeError("expected byte buffer");
  return new Uint8Array(data.buffer, data.byteOffset, data.byteLength);
}

export function validHost(host) {
  if (typeof host !== "string" || !host || host.length >= 128) return false;
  if (/^[0-9.]+$/.test(host)) {
    const parts = host.split(".");
    return parts.length === 4 && parts.every(p => /^(0|[1-9][0-9]{0,2})$/.test(p) && Number(p) <= 255);
  }
  return host.split(".").every(p => /^[a-z0-9](?:[a-z0-9-]{0,61}[a-z0-9])?$/i.test(p));
}

export default class TCP {
  #id;
  #port;
  #address;
  #format;
  #ready = false;
  #rx = new Uint8Array();
  #credit = 0;
  #written = false;
  #handlers;

  constructor(options, host = null) {
    const {address, port, tls, from, keepAlive, noDelay, target, timeout = 15000,
      format = "buffer", onReadable, onWritable, onError} = options;
    if (!validHost(address) || !Number.isInteger(port) || port < 1 || port > 65535)
      throw RangeError("IPv4 address or host and port required");
    if (from !== undefined || keepAlive !== undefined || (noDelay !== undefined && noDelay !== false))
      throw RangeError("unsupported TCP option");
    if (host === null && tls !== undefined) throw TypeError("use the TLS transport");
    for (const cb of [onReadable, onWritable, onError])
      if (cb !== undefined && typeof cb !== "function") throw TypeError("expected callback");
    this.format = format;
    if (target !== undefined) this.target = target;
    if (active.size >= 2) throw RangeError("network transport busy");
    this.#port = port;
    this.#handlers = {onReadable, onWritable, onError};
    this.#id = globalThis.__k151Open(port, host, timeout, address);
    active.add(this);
  }

  get remoteAddress() { return this.#ready ? this.#address : undefined; }
  get remotePort() { return this.#ready ? this.#port : undefined; }
  get format() { return this.#format; }
  set format(value) {
    if (value !== "buffer" && value !== "number") throw RangeError("invalid socket format");
    this.#format = value;
  }
  close() {
    if (!active.has(this)) return;
    active.delete(this);
    this.#handlers = undefined;
    this.#ready = false;
    this.#rx = new Uint8Array();
    globalThis.__k151Close(this.#id);
  }
  read(destination) {
    if (!active.has(this)) throw SyntaxError("closed socket");
    if (!this.#rx.length) return;
    if (this.#format === "number") {
      const byte = this.#rx[0];
      this.#rx = this.#rx.subarray(1);
      return byte;
    }
    const allocate = destination === undefined || typeof destination === "number";
    const output = allocate ? undefined : view(destination);
    const length = allocate ? destination ?? this.#rx.length : output.length;
    if (!Number.isInteger(length) || length <= 0) throw RangeError("invalid byte count");
    const part = this.#rx.subarray(0, length);
    this.#rx = this.#rx.subarray(part.length);
    if (!output) return part.slice().buffer;
    output.set(part);
    return part.length;
  }
  write(value, options) {
    if (!active.has(this)) throw SyntaxError("closed socket");
    if (this.#format === "number" && (!Number.isInteger(value) || value < 0 || value > 255))
      throw RangeError("invalid byte");
    const bytes = this.#format === "number" ? Uint8Array.of(value) : view(value);
    if (!this.#ready || bytes.length > this.#credit) throw Error("would block");
    // Fragment hints do not change the stream semantics. Keep the queue
    // bounded even when a caller passes a view into a much larger buffer.
    if (bytes.length) {
      this.#credit = globalThis.__k151Write(this.#id, bytes.slice().buffer);
      this.#written = true;
    }
    return this.#credit;
  }
  #fail(error) {
    const callback = this.#handlers.onError;
    this.close();
    callback?.call(this, error);
  }
  [advance]() {
    let status;
    try {
      status = globalThis.__k151Poll(this.#id, !this.#rx.length);
    } catch (e) {
      this.#fail(e);
      return;
    }
    if (status.state === "opening") return;
    if (status.data?.byteLength) this.#rx = new Uint8Array(status.data);
    const terminal = status.state === "eof" || status.state === "error";
    if (terminal && !this.#rx.length) {
      const error = new Error(status.state === "eof" ? "socket disconnected" : "connection error");
      error.code = status.error ?? 0;
      this.#fail(error);
      return;
    }
    const notify = !this.#ready || this.#written || status.writable > this.#credit;
    this.#credit = terminal ? 0 : status.writable;
    this.#ready = true;
    this.#address = status.address;
    this.#written = false;
    const pending = this.#rx.length;
    try {
      if (this.#rx.length) this.#handlers.onReadable?.call(this, this.#rx.length);
      if (terminal && active.has(this) && pending === this.#rx.length) {
        // A stalled reader cannot keep a dead connection reserved forever.
        this.#rx = new Uint8Array();
      }
      if (active.has(this) && notify && this.#credit > 0)
        this.#handlers.onWritable?.call(this, this.#credit);
    } catch (e) {
      if (!active.has(this)) throw e;
      this.#fail(e);
    }
  }
}
