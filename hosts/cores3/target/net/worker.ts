/// <reference path="./embedded.d.ts" />
import { io } from "@pocketjs/framework/io";
import device from "embedded:provider/builtin";
import SMBus from "embedded:io/smbus";

function readHead() {
  const head = new SMBus({ ...device.i2c.internal, address: 0x68, hz: 100000 });
  try {
    return head.readUint8(0x10);
  } finally {
    head.close();
  }
}

async function serve() {
  const out = io.channel("result");
  const isolated = device.io.SMBus === SMBus && !("frame" in globalThis) &&
    !("workerControl" in globalThis) && !("__audioPush" in globalThis);
  let count = 0;
  for await (const request of io.channel("request").observe()) {
    if (request.length !== 2) throw Error("bad request");
    const [generation, id] = request;
    // The cancellation probe must never hold a bus handle during shutdown.
    const value = id === 255 ? 0 : readHead();
    if (!out.publish(Uint8Array.of(generation, id, value, ++count, +isolated)))
      throw Error("result ring full");
  }
}
void serve();
