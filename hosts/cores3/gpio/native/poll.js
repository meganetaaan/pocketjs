const listeners = new Set();

export function watch(fn) {
  listeners.add(fn);
  return () => listeners.delete(fn);
}

export function pollPins() {
  for (const fn of [...listeners]) {
    if (listeners.has(fn)) fn();
  }
}
