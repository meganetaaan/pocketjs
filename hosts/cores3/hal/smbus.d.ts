import I2C, { type ByteSource, type SensorOptions } from "./i2c.js";
export default class SMBus extends I2C {
  constructor(options: SensorOptions & {stop?: boolean});
  readUint8(register: number): number;
  readUint16(register: number, bigEndian?: boolean): number;
  readBuffer(register: number, length: number): ArrayBuffer;
  readBuffer(register: number, destination: ByteSource): number;
  writeUint8(register: number, value: number): void;
  writeUint16(register: number, value: number, bigEndian?: boolean): void;
  writeBuffer(register: number, source: ByteSource): void;
  sendByte(command: number): void;
  receiveByte(): number;
}
