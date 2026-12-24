import ModdableClient from "../https/httpclient.js";
import TCP, {validHost} from "./tcp.js";
import TLS from "./tls.js";

// The native connection task resolves names off the UI thread. An explicit
// synchronous resolver can override the address without changing TLS SNI.
function resolverFor(dns, host) {
  let destination = host;
  if (dns) {
    destination = undefined;
    const resolver = new dns.io(dns);
    try {
      resolver.resolve({
        host,
        onResolved(name, address) { if (name === host) destination = address; },
        onError() { destination = undefined; }
      });
    } finally { resolver.close?.(); }
    if (!validHost(destination)) throw RangeError("synchronous resolver required");
  }
  const address = destination;
  return class {
    resolve({onResolved}) { onResolved(host, address); }
  };
}

export default class HTTPClient {
  #client;
  #queued = 0;
  constructor(options) {
    const {host, dns, socket = {io: TCP}, target, onError} = options;
    if (!validHost(host))
      throw RangeError("invalid HTTP host");
    if (socket.io !== TCP && socket.io !== TLS) throw RangeError("unsupported transport");
    if (socket.io !== TLS && socket.tls !== undefined) throw RangeError("use the TLS transport");
    if (socket.tls?.host !== undefined && socket.tls.host !== host)
      throw RangeError("TLS hostname must match HTTP host");
    if (onError !== undefined && typeof onError !== "function") throw TypeError("expected callback");
    if (target !== undefined) this.target = target;
    const resolver = resolverFor(dns,host);
    const transport = socket.io === TLS ? {...socket, tls: socket.tls ?? {}} : socket;
    const defaultPort = socket.io === TLS ? 443 : 80;
    const port = options.port ?? defaultPort;
    // Moddable writes this authority verbatim. The resolver supplies the bare name for TLS.
    const authority = port === defaultPort ? host : host + ":" + port;
    // Moddable reports errors from socket construction synchronously. Promote
    // these to exceptions before the caller receives an unusable client.
    let failure;
    this.#client = new ModdableClient({
      host: authority, port, socket: transport, dns: {io: resolver},
      onError: (error) => {
        if (!this.#client) {
          failure = error;
          return;
        }
        this.close();
        onError?.call(this, error);
      }
    });
    if (failure) throw failure;
  }
  get format() { return "buffer"; }
  set format(value) { if (value !== "buffer") throw RangeError("HTTP format"); }
  close() {
    this.#client?.close();
    this.#client = undefined;
  }
  request(options) {
    if (!this.#client) throw SyntaxError("closed HTTP client");
    if (this.#queued >= 8) throw RangeError("HTTP queue full");
    const {method = "GET", path = "/", headers = new Map(), onDone} = options;
    if (!/^[A-Z]+$/.test(method) || !/^\/[\x21-\x7e]*$/.test(path)) throw RangeError("request line");
    const snapshot = new Map();
    for (const [name, value] of headers) {
      if (typeof name !== "string" || !/^[A-Za-z0-9_-]+$/.test(name) || !/^[\t\x20-\x7e]*$/.test(value))
        throw RangeError("HTTP header");
      snapshot.set(name, String(value));
    }
    const {headersMask, onHeaders} = options;
    const mask = headersMask && new Set(headersMask);
    const client = this;
    const request = this.#client.request({...options, method, path, headers:snapshot,
      headersMask: undefined,
      onHeaders(status, response, text) {
        if (mask) for (const key of response.keys()) if (!mask.has(key)) response.delete(key);
        onHeaders?.call(this, status, response, text);
      },
      onDone(error) {
      if (!client.#client) return;
      --client.#queued;
      onDone?.call(this, error);
    }});
    ++this.#queued;
    return request;
  }
}
