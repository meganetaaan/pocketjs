const observers = new Set();
let state = 0, pending, joinStarted = false;

export function poll() {
  if (!observers.size && !pending) return;
  const next = globalThis.__stationState();
  if (state !== next || joinStarted) {
    joinStarted = false;
    state = next;
    for (const item of [...observers]) {
      if (observers.has(item)) item.notify();
    }
  }
  if (pending) {
    let results;
    try { results = globalThis.__stationScan(); }
    catch (error) { pending = undefined; throw error; }
    if (!results) return;
    const {owner, onFound, onComplete, secure} = pending;
    pending = undefined;
    for (const result of results) {
      if (!observers.has(owner)) return;
      if (!secure || result.security !== "open") onFound.call(owner, result);
    }
    if (observers.has(owner)) onComplete?.call(owner);
  }
}

globalThis.__stationDispatch = poll;

function validateChannel(channel) {
  if (!Number.isInteger(channel) || channel < 0 || channel > 14) throw RangeError("channel");
}

export default class WiFi {
  #callback;
  constructor({port=0, onChanged, target}={}) {
    if (port !== 0) throw new RangeError("station 0 only");
    if (onChanged !== undefined && typeof onChanged !== "function") throw new TypeError();
    if (globalThis.__stationJoin) globalThis.__stationState(true);
    this.#callback = onChanged;
    if (target !== undefined) this.target = target;
    observers.add(this);
  }
  #check() { if (!observers.has(this)) throw SyntaxError("closed"); }
  notify() { this.#callback?.call(this,"connection"); }
  close() {
    observers.delete(this);
    this.#callback = undefined;
    if (pending?.owner === this) pending = {};
  }
  connect({SSID, password="", BSSID, channel=0, secure=false}) {
    this.#check();
    validateChannel(channel);
    if (typeof SSID !== "string" || !SSID || SSID.includes("\0")) throw TypeError("SSID");
    if (typeof password !== "string" || (secure && !password)) throw TypeError("password");
    let bytes = null;
    if (BSSID !== undefined) {
      if (typeof BSSID !== "string" || !/^([\da-f]{2}:){5}[\da-f]{2}$/i.test(BSSID)) throw RangeError("BSSID");
      bytes = Uint8Array.from(BSSID.split(":"), x => parseInt(x,16)).buffer;
    }
    globalThis.__stationJoin(SSID,password,channel,bytes);
    // JOINING can return to IDLE between two frames.
    joinStarted = true;
  }
  disconnect() { this.#check(); globalThis.__stationJoin(); }
  scan({onFound, onComplete, channel=0, frequency=2.4, secure=false}) {
    this.#check();
    validateChannel(channel);
    if (frequency !== 2.4 || pending) throw RangeError("station unavailable for scan");
    if (typeof onFound !== "function" || (onComplete !== undefined && typeof onComplete !== "function"))
      throw TypeError("scan callback");
    globalThis.__stationScan(channel);
    pending = {owner:this, onFound, onComplete, secure};
  }
  get connection() { this.#check(); return globalThis.__stationState(); }
  get MAC() { this.#check(); return globalThis.__stationInfo().MAC; }
  get address() { this.#check(); return globalThis.__stationInfo().address; }
  get BSSID() { this.#check(); return globalThis.__stationInfo().BSSID; }
  get SSID() { this.#check(); return globalThis.__stationInfo().SSID; }
  get RSSI() { this.#check(); return globalThis.__stationInfo().RSSI; }
  get channel() { this.#check(); return globalThis.__stationInfo().channel; }
}
