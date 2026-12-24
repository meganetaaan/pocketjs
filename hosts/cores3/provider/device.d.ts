import I2C from "../hal/i2c.js";
import SMBus from "../hal/smbus.js";
type Bus = {readonly internal: Readonly<{data: 12; clock: 11; port: 1; io: typeof I2C}>};
declare const device: Readonly<{
  io: Readonly<{I2C: typeof I2C; SMBus: typeof SMBus}>;
  i2c: Bus;
  I2C: Bus;
}>;
export default device;
