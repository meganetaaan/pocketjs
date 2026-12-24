import I2C from "embedded:io/i2c";
import SMBus from "embedded:io/smbus";

// Stack-chan's CoreS3 host selects port 1 for the shared internal bus.
const internal = Object.freeze({ data: 12, clock: 11, port: 1, io: I2C });
const i2c = Object.freeze({ internal });
const io = Object.freeze({ I2C, SMBus });
export default Object.freeze({ io, i2c, I2C: i2c });
