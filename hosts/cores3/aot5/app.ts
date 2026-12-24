/// <reference path="./sensor.d.ts" />
import SMBus from "embedded:io/smbus";
import I2C from "embedded:io/i2c";
import Serial from "embedded:io/serial";
import Digital from "embedded:io/digital";
import PWM from "embedded:io/pwm";
import { createSignal } from "solid-js";
import type { i32 } from "@pocketjs/framework/solid/std";

export const [count, setCount] = createSignal<i32>(-1);
const [imu, setImu] = createSignal<i32>(-1);
const [echo, setEcho] = createSignal<i32>(-1);
const [level, setLevel] = createSignal<i32>(-1);

function readHead(): void {
  const bus = new SMBus({data: 12, clock: 11, port: 1, address: 0x68, hz: 100000});
  setCount(bus.readUint8(0x10));
  bus.close();
}

function readChipId(): void {
  const imuBus = new I2C({data: 12, clock: 11, port: 1, address: 0x69, hz: 400000});
  setImu(new Uint8Array(imuBus.writeRead(Uint8Array.of(0), 1))[0]);
  imuBus.close();
}

function echoByte(): void {
  const uart = new Serial({port: 2, transmit: 0, receive: 0, baud: 115200, format: "number"});
  uart.write(0xa5);
  setEcho(uart.read()!);
  uart.close();
}

function readInput(): void {
  const input = new Digital({pin: 100, mode: Digital.Input});
  setLevel(input.read());
  input.close();
}

function setDuty(): void {
  const pwm = new PWM({pin: 101, hz: 1000, resolution: 8});
  pwm.write(128);
  pwm.close();
}

export function tap(): void {
  readHead();
  readChipId();
  echoByte();
  readInput();
  setDuty();
}
