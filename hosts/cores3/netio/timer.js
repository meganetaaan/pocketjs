// Moddable HTTPClient only uses zero-delay timers. Run one generation per
// frame, before polling the socket, so a final read can complete before FIN.
const pending = new Set();
export default {
  set(callback, delay = 0) {
    if (delay !== 0 || pending.size >= 16) throw RangeError("HTTP timer capacity");
    const event = {callback};
    pending.add(event);
    return event;
  },
  clear(event) { pending.delete(event); }
};
export function drain() {
  for (const event of [...pending]) {
    if (pending.delete(event)) event.callback();
  }
}
