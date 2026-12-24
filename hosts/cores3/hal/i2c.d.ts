export type ByteSource = ArrayBuffer | ArrayBufferView;
export type SensorOptions = {
  data: 12;
  clock: 11;
  port?: 1;
  format?: "buffer";
  target?: unknown;
  timeout?: number;
} & ({address: 0x69; hz: 400000} | {address: 0x68; hz: 100000});

export default class I2C {
  constructor(options: SensorOptions);
  format: "buffer";
  target?: unknown;
  read(length: number, stop?: boolean): ArrayBuffer;
  read(destination: ByteSource, stop?: boolean): number;
  write(source: ByteSource, stop?: boolean): void;
  writeRead(source: ByteSource, length: number, stop?: boolean): ArrayBuffer;
  writeRead(source: ByteSource, destination: ByteSource, stop?: boolean): number;
  close(): void;
}
