declare module "embedded:io/smbus" {
  const value: typeof import("../hal/smbus.js").default;
  export default value;
}
declare module "embedded:io/i2c" {
  const value: typeof import("../hal/i2c.js").default;
  export default value;
}
declare module "embedded:io/serial" {
  export default class Serial {
    constructor(options: {port: number; transmit: number; receive: number; baud: number; format: "number"});
    write(value: number): void;
    read(): number | undefined;
    close(): void;
  }
}
declare module "embedded:io/digital" {
  export default class Digital {
    static readonly Input: 0;
    constructor(options: {pin: number; mode: number});
    read(): number;
    close(): void;
  }
}
declare module "embedded:io/pwm" {
  export default class PWM {
    constructor(options: {pin: number; hz: number; resolution: number});
    write(duty: number): void;
    close(): void;
  }
}
