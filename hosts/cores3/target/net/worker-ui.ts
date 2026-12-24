import { worker } from "@pocketjs/framework/worker/channels";

type Channel = ReturnType<typeof worker.channel>;

export function runWorker(demo: boolean) {
  const host = globalThis as any;
  const render = host.frame;
  let frames = 0;
  let generation = 1;
  let received = 0;
  let request: Channel | undefined;
  let result: Channel | undefined;
  let expired: Channel | undefined;
  let lastView: ReturnType<Channel["observe"]>[number] | undefined;
  const values: number[] = [];
  function mustReject(action: () => unknown) {
    try { action(); } catch { return; }
    throw Error("expired channel remained usable");
  }

  function step() {
    if (++frames > 300) throw Error("worker timeout");
    if ((demo && frames < 15) || !host.workerReady()) return;
    const total = demo && generation === 1 ? 3 : 1;
    if (!request || !result) {
      request = worker.channel("request");
      result = worker.channel("result");
      if (expired) mustReject(() => expired!.publish(Uint8Array.of(1, 255)));
      let rejected = false;
      try { request.publish(new Uint8Array(3)); }
      catch (error) { rejected = error instanceof RangeError; }
      if (!rejected) throw Error("oversize request accepted");
      for (let id = 1; id <= total; id++) {
        if (!request.publish(Uint8Array.of(generation, id))) throw Error("request ring full");
      }
      return;
    }
    for (const reply of result.observe()) {
      lastView = reply;
      ++received;
      if (reply.length !== 5 || reply.u8(0) !== generation || reply.u8(1) !== received ||
          reply.u8(3) !== received || reply.u8(4) !== 1 || received > total)
        throw Error("stale or invalid worker reply");
      values.push(reply.u8(2));
    }
    if (received !== total) return;
    if (demo && generation === 1) {
      const oldBridge = host.__pocketWorkerChannels;
      if (!request.publish(Uint8Array.of(generation, 255))) throw Error("cancel probe");
      if (!host.workerControl(0)) throw Error("worker close");
      expired = request;
      mustReject(() => lastView!.u8(0));
      let detached = false;
      try { oldBridge.publish(1, Uint8Array.of(1, 255)); }
      catch { detached = true; }
      if (!detached) throw Error("post after close");
      generation++;
      received = 0;
      request = result = undefined;
      if (!host.workerControl(1)) throw Error("worker restart");
      return;
    }
    host.workerProbeDone = true;
    console.log("worker_success", JSON.stringify({ generation, values, frames }));
    host.frame = render;
  }

  host.frame = (...args: any[]) => {
    try { step(); }
    catch (error) {
      host.frame = render;
      console.log("worker_failure", String(error));
    }
    return render(...args);
  };
}
