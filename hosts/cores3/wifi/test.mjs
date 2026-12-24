import assert from "node:assert/strict";
import WiFi, {poll} from "./station.js";

let state = 0, results, calls = 0, channel;
globalThis.__stationState = start => {
  if (start && !state) state = 100;
  return state;
};
globalThis.__stationInfo = () => state === 500 ? {address:"192.0.2.5"} : {};
globalThis.__stationJoin = (...args) => {
  if (args.length) {
    assert.equal(args[2],6);
    assert.deepEqual([...new Uint8Array(args[3])],[0,1,2,3,4,5]);
    state = 300;
  } else state = 200;
};
globalThis.__stationScan = value => {
  if (value !== undefined) channel = value;
  else return results;
};

const seen = [];
const owner = new WiFi({onChanged(property) {
  assert.equal(property,"connection");
  assert.equal(this, owner);
  seen.push(this.connection);
}});
const closed = new WiFi({onChanged(){calls++;}});
closed.close();
closed.close();
assert.throws(()=>closed.disconnect(),SyntaxError);
assert.throws(()=>closed.connection,SyntaxError);
poll();
state = 200;
poll();
assert.throws(()=>owner.connect({SSID:"fixture",secure:true}),TypeError);
assert.throws(()=>owner.connect({SSID:"fixture",BSSID:"bad"}),RangeError);
owner.connect({SSID:"fixture",channel:6,BSSID:"00:01:02:03:04:05"});
poll();
state = 400;
poll();
state = 500;
poll();
assert.equal(owner.address,"192.0.2.5");
owner.disconnect();
poll();
assert.equal(owner.address,undefined);
assert.deepEqual(seen,[100,200,300,400,500,200]);
owner.connect({SSID:"fixture",channel:6,BSSID:"00:01:02:03:04:05"});
state = 200; // Join failed before the next UI frame.
poll();
poll();
assert.deepEqual(seen,[100,200,300,400,500,200,200]);
const records = [];
owner.scan({channel:1,secure:true,onFound(ap){records.push(ap.security);},onComplete(){records.push("end");}});
assert.equal(channel,1);
assert.throws(()=>owner.scan({onFound(){}}),RangeError);
poll();
results = [{security:"open"},{security:"WPA2"}];
poll();
assert.deepEqual(records,["WPA2","end"]);
owner.scan({onFound(){calls++;},onComplete(){calls++;}});
owner.close();
poll();
assert.equal(calls,0);
console.log("PASS WiFi lifecycle, filters, reentry and close suppression (mock station)");
