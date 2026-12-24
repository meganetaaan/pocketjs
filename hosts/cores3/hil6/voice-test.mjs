import assert from "node:assert/strict";
import { readFileSync } from "node:fs";

const source = readFileSync(new URL("./voice.js", import.meta.url), "utf8")
  .replace(/embedded:io\/audio\/(in|out)/g,
    (_, name) => new URL("../soundio/" + name + ".js", import.meta.url).href);
const {voice} = await import("data:text/javascript;base64," + Buffer.from(source).toString("base64"));

// Empty buffers stand in for DMA blocks. Only the metadata is simulated.
for (const scenario of ["success", "silence", "clip", "underrun", "overrun", "mute",
    "drain", "cleanup", "cancel-input", "cancel-output", "timeout", "not-armed", "push-error"]) {
  const held = [false,false], enabled = [false,false], buffers = [];
  const results = [];
  let rx = 0, tx = 0, accepted = 0, played = 0, volume;
  let status;
  globalThis.__audioReserve = (input, open) => {
    if (scenario === "not-armed" && open) throw Error("not armed");
    assert.notEqual(held[+input], open);
    held[+input] = open;
    enabled[+input] = false;
  };
  globalThis.__audioEnable = (input, on) => {
    assert(held[+input]);
    if (on) assert(!enabled[+!input]);
    enabled[+input] = on;
  };
  globalThis.__audioAvailable = () => rx;
  globalThis.__audioReady = () => 30720 - tx;
  globalThis.__audioVolume = v => { volume = v; };
  globalThis.__audioPull = n => {
    assert(enabled[1] && n <= rx);
    rx -= n;
    const data = new ArrayBuffer(n);
    buffers.push(data);
    return data;
  };
  globalThis.__audioPush = data => {
    if (scenario === "push-error") throw Error("write failure");
    assert(!enabled[1] && volume === 0.125);
    assert.equal(data, buffers[accepted++]);
    tx += data.byteLength;
    assert(tx <= 30720);
  };
  globalThis.__voiceStatus = () => status;
  const step = voice(0, (ok, metrics) => results.push({ok,metrics}));
  for (let n = 0; n < 1250; n++) {
    const now = n*5;
    if (scenario !== "timeout") {
      if (enabled[1] && n < 200) rx += 960;
      if (enabled[0] && tx) { tx -= 960; played += 960; }
      if (n % 7 === 3 || n === 199) globalThis.__audioDispatch();
    }
    if (played === 192000 && n > 404) {
      status = {bytes:192000, played, peak:512, energy:scenario === "silence" ? 0 : 96000*100*100,
        clip:+(scenario==="clip"), drained:+(scenario!=="drain"), muted:+(scenario!=="mute"),
        cleanup:+(scenario!=="cleanup"), under:+(scenario==="underrun"), over:+(scenario==="overrun")};
    }
    if (!held.some(Boolean) && !status && n > 1) status = {cleanup:1, muted:1};
    if (n % 6 === 0) step(now, scenario === "cancel-input" && n === 30 ||
      scenario === "cancel-output" && n === 240);
  }
  assert.equal(results.length,1,scenario);
  const {ok,metrics} = results[0];
  assert.equal(ok, scenario === "success", scenario);
  assert(!held.some(Boolean) && !enabled.some(Boolean));
  assert(Object.values(metrics).every(Number.isFinite));
  if (scenario === "success") {
    assert.equal(accepted,buffers.length);
    assert.equal(metrics.rms,100);
    assert.equal(metrics.played,192000);
  }
  if (scenario.startsWith("cancel-")) assert.equal(metrics.cancelled,1);
  if (scenario === "timeout") assert.equal(metrics.timeout,1);
  console.log("PASS voice metadata mock",scenario);
}
