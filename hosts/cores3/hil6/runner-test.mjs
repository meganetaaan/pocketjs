import assert from "node:assert/strict";
import {install} from "./runner.js";

let action=0, now=0, renders=0, reports=[], events=0, pending;
const host={frame(){renders++;}, __hilAction:()=>action, __hilMillis:()=>now,
  __hilDone(){action=0;}};
function mock(start, finish) {
  events++;
  pending=finish;
  return (time,cancel)=>{
    if (cancel) finish(false,{cancelled:1});
    if (time-start>=200) finish(true,{bytes:512,privateValue:11,content:1});
  };
}
const trace=console.log;
console.log = line=>reports.push(line);
install(host,mock,mock);
function advance(ms=33) {now+=ms; host.frame();}
advance();
assert.equal(events,0);
action=1;
advance();
advance(50);
advance(155);
assert.equal(reports.length,1);
assert.match(reports[0],/^HIL4 RESULT NET /);
assert.ok(!reports[0].includes("privateValue"));
assert.match(reports[0],/"ui":0/);
const stale=pending;
action=2;
advance();
stale(true,{bytes:999});
action=-1;
advance();
assert.match(reports[1],/^HIL4 RESULT VOICE .*"ok":0.*"cancelled":1/);
let retry;
host.__voiceUI=(text, busy)=>{retry=[text,busy];};
action=-1;
advance();
assert.deepEqual(retry,["Retry",false]);
assert.equal(reports.length,2);
assert.equal(events,2);
assert.equal(renders,7);
console.log=trace;
console.log("PASS no implicit activity, numeric allowlist, UI overrun, stale result and cancellation");
