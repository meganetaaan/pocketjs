export default class PWM {
  #io;
  #resolution;
  constructor({pin, hz = 1000, resolution = 8, format = "number", target}) {
    this.format = format;
    this.target = target;
    this.#io = globalThis.__pin(1, pin, resolution, hz, 0);
    this.#resolution = resolution;
  }
  get hz() {
    if (!this.#io) throw new SyntaxError("closed PWM");
    return this.#io(3);
  }
  get resolution() {
    if (!this.#io) throw new SyntaxError("closed PWM");
    return this.#resolution;
  }
  get format() { return "number"; }
  set format(value) {
    if (value !== "number") throw new RangeError("invalid format");
  }
  write(value) {
    if (!this.#io) throw new SyntaxError("closed PWM");
    this.#io(1, +value);
  }
  close() {
    this.#io?.();
    this.#io = undefined;
  }
}
