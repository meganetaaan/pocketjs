import assert from "node:assert/strict";
import {registerHooks} from "node:module";
import {pollPins} from "../gpio/native/poll.js";
registerHooks({resolve(id,ctx,next){
  const path = new Map([["embedded:io/digital","../gpio/native/digital.js"],["embedded:io/serial","../serial/serial.js"]]).get(id);
  return path ? {url:new URL(path,import.meta.url).href,shortCircuit:true} : next(id,ctx);
}});
const {pins} = await import("./pins.js");
for(const scenario of ["ok","lost","stuck","corrupt","stop","timeout","busy"]) {
  let leases=0, level=0, pending=false, edge=0, report;
  const queue=[];
  globalThis.__pinsIdle=()=>leases===0 && scenario!=="busy";
  globalThis.__pin=(kind,pin,mode,rate,initial)=>{
    leases++;
    if(kind===2) assert.deepEqual([pin,mode],[1,2]);
    else if(pin===1) {assert.equal(mode,8);level=initial;}
    else {assert.equal(mode,0);edge=rate;pending=false;}
    return (op,data)=>{
      if(op===undefined){leases--;return;}
      if(kind===2) {
        if(op===2) return 65536 | Math.min(13,queue.length);
        if(op===1) {
          if(scenario!=="timeout")queue.push(...new Uint8Array(data));
          if(scenario==="corrupt")queue[0]^=1;
          return;
        }
        new Uint8Array(data).set(queue.splice(0,data.byteLength));
        return data.byteLength;
      }
      if(op===0)return scenario==="stuck"?0:level;
      if(op===2){const result=pending;pending=false;return result;}
      if(data!==level && (edge & (data?1:2)) && scenario!=="lost")pending=true;
      level=data;
    };
  };
  const step=pins(0,(ok,metrics)=>{assert.equal(report,undefined);report={ok,metrics};});
  for(let frame=1;frame<250;frame++){step(frame*33,scenario==="stop" && frame===8);pollPins();}
  assert.equal(leases,0);
  assert.equal(report.ok,scenario==="ok",scenario);
  if(report.ok) assert.deepEqual(report.metrics,{rise:4,fall:4,both:8,stale:0,uart:2,bytes:128,idle:1,error:0});
}
console.log("PASS external adapter mock, edge filters, fragmented UART, missed IRQ, stuck, corruption, cancel, timeout, busy");
