import assert from "node:assert/strict";
import {registerHooks} from "node:module";

registerHooks({
  resolve(name, ctx, next) {
    if (name === "timer")
      return {url:new URL("./timer.js", import.meta.url).href, shortCircuit:true};
    return next(name,ctx);
  }
});
const {default:TCP} = await import("./tcp.js");
const {default:TLS} = await import("./tls.js");
const {default:HTTPClient} = await import("./http.js");
let id, state, rx, tx, credit, code;
const capacity = 17;
let next = 0;
globalThis.__k151Open = (port,host,timeout) => {
  if (id) throw RangeError("mock busy");
  assert(Number.isInteger(port) && timeout > 0);
  state = "open";
  credit = capacity;
  tx = Buffer.alloc(0);
  rx = Buffer.alloc(0);
  id = ++next;
  return id;
};
globalThis.__k151Close = handle => {
  assert.equal(handle,id);
  id = 0;
};
globalThis.__k151Write = (handle,data) => {
  assert.equal(handle,id);
  assert(data instanceof ArrayBuffer && data.byteLength <= credit);
  tx = Buffer.concat([tx,Buffer.from(data)]);
  return credit -= data.byteLength;
};
globalThis.__k151Poll = (handle,pull) => {
  assert.equal(handle,id);
  const part = pull ? rx.subarray(0,13) : new Uint8Array();
  rx = rx.subarray(part.length);
  credit = capacity;
  return {writable:credit, state, error:code, data:new Uint8Array(part).buffer};
};
const address = "127.0.0.1";
const port = 33217;
const dispatch = globalThis.__k151Dispatch;
const options = {address, port};
assert.throws(()=>new TCP({...options,address:"192.0.2.999"}),RangeError);
assert.throws(()=>new TLS({...options,tls:{host:"localhost",verify:false}}),RangeError);

const order = [];
let replacement;
const socket = new TCP({...options,
  onWritable(count) {
    assert.equal(count,capacity);
    assert.throws(()=>this.write(new Uint8Array(capacity+1)));
    this.format = "number";
    assert.equal(this.write(255),capacity-1);
    this.format = "buffer";
    this.write(Uint8Array.of(123,1,9).subarray(1,2));
  },
  onReadable() { order.push(new Uint8Array(this.read(1))[0]); },
  onError(e) {
    assert.equal(e.code,42);
    order.push("EOF");
    replacement = new TCP({...options,onWritable(){ this.close(); }});
  }
});
assert.throws(()=>new TCP(options));
dispatch();
assert.deepEqual([...tx],[255,1]);
rx = Buffer.from([255,1]);
state = "eof";
code = 42;
dispatch();
dispatch();
dispatch();
assert.deepEqual(order,[255,1,"EOF"]);
assert.throws(()=>socket.read(),SyntaxError);
socket.close();
dispatch();
assert.equal(id,0);

for (const io of [TCP,TLS]) {
  const body = Uint8Array.from({length:2175},(_,i)=>i&255);
  const client = new HTTPClient({socket:{io},port,host:"localhost"});
  let error, sent=0, done=false;
  let seen;
  const received=[];
  client.request({
    headersMask:["content-length"],
    onHeaders(status, headers) { seen = [...headers.keys()]; },
    method:"POST", path:"/arbitrary?q=123",
    headers:new Map([["Content-Length",String(body.length)]]),
    onWritable(count){
      const part=body.subarray(sent,sent+Math.min(count,8));
      this.write(part);
      sent+=part.length;
    },
    onReadable(count){
      const part=new Uint8Array(this.read(Math.min(5,count)));
      received.push(...part);
    },
    onDone(e){ error=e; done=true; client.close(); }
  });
  for(let i=0;i<600 && sent<body.length;i++) dispatch();
  assert.equal(sent,body.length);
  assert.deepEqual([...tx.subarray(-sent)],[...body]);
  assert(tx.toString("latin1").startsWith("POST /arbitrary?q=123 HTTP/1.1\r\n"));
  assert(tx.toString("latin1").includes("\r\nhost: localhost:" + port + "\r\n"));
  rx=Buffer.concat([Buffer.from("HTTP/1.1 200 OK\r\nX-Ignore: abcdabcdabcdabcdabcdabcdabcdabcdabcdabcdabcdabcdabcd\r\nContent-Length: "+body.length+"\r\n\r\n"),body]);
  for(let i=0;i<1000 && !done;i++) {
    if(rx.length<=13) state="eof";
    dispatch();
  }
  assert(done && !error,String(error));
  assert.deepEqual(seen,["content-length"]);
  assert.equal(id,0);
  assert.deepEqual(received,[...body]);
}
console.log("PASS socket credit, EOF ordering, re-open, HTTP + HTTPS binary fragmentation (mock transport)");
const clientOptions = {host:"localhost",port};
const occupied = new TCP(options);
assert.throws(()=>new HTTPClient(clientOptions),RangeError);
occupied.close();
assert.throws(()=>new HTTPClient({
  ...clientOptions, dns:{io:class {resolve(o){o.onResolved("other.invalid","192.0.2.1");}}}
}),RangeError);
assert.equal(id,0);

const cancelled = new HTTPClient(clientOptions);
let lateCount = 0;
const late = () => ++lateCount;
for(let i=0;i<8;i++) cancelled.request({onDone:late});
assert.throws(()=>cancelled.request({}),RangeError);
cancelled.close();
cancelled.close();
dispatch();
assert.throws(()=>cancelled.request({}),SyntaxError);
assert.equal(id,0);

const failed = new HTTPClient({...clientOptions,onError:late});
let errors = 0;
failed.request({onDone(error) {
  assert.equal(error.code,-9984);
  failed.close();
  ++errors;
}});
code = -9984;
state = "error";
dispatch();
dispatch();
assert.equal(id,0);
assert.equal(errors,1);
console.log("PASS busy, DNS rejection, queue limit, cancellation, terminal error once");

assert.equal(lateCount,0);
for (const onReadable of [undefined, () => {}]) {
  let reason;
  new TCP({...options,onReadable,onError(e){reason=e.code;}});
  rx=Buffer.from([7]);
  state="error";
  code=116;
  dispatch();
  dispatch();
  assert.equal(reason,116);
  assert.equal(id,0);
}
console.log("PASS stalled terminal readers, close suppression, fragmented masked headers");

const pendingSockets = new Map();
globalThis.__k151Open = (port, host, timeout, address) => {
  pendingSockets.set(++next,{port, host, timeout, address, data:new Uint8Array()});
  return next;
};
globalThis.__k151Close = handle => assert(pendingSockets.delete(handle));
globalThis.__k151Poll = (handle, pull) => {
  const conn = pendingSockets.get(handle);
  const data = pull ? conn.data : undefined;
  if (pull) conn.data = new Uint8Array();
  return {state:"open", address:"192.0.2.3", writable:capacity, data:data?.buffer};
};
globalThis.__k151Write = (handle, data) => {
  pendingSockets.get(handle).data = new Uint8Array(data);
  return capacity - data.byteLength;
};
const results = [];
for (const tag of [7,9]) {
  let sent = false;
  new TCP({address:"192.0.2.3",port,
    onWritable(size) {
      if (sent) return;
      assert.equal(this.remoteAddress,"192.0.2.3");
      assert.throws(() => this.write(new Uint8Array(size+1)));
      assert.equal(this.write(new Uint8Array(size).fill(tag)),0);
      sent = true;
    },
    onReadable(count) {
      results.push(new Uint8Array(this.read(count)));
      this.close();
    }
  });
}
assert.throws(()=>new TCP(options),RangeError);
dispatch(true);
dispatch(true);
assert.equal(results.length, 0);
dispatch(true);
assert.equal(results.length, 1);
dispatch(true);
assert.deepEqual(results,[new Uint8Array(capacity).fill(7),new Uint8Array(capacity).fill(9)]);
assert.equal(pendingSockets.size,0);
const remote = new HTTPClient({host:"sample.invalid",socket:{io:TLS}});
const request = pendingSockets.get(next);
assert.equal(request.port,443);
assert.equal(request.host,"sample.invalid");
assert.equal(request.address,"sample.invalid");
remote.close();
const custom = new HTTPClient({host:"sample.invalid",port:8443,socket:{io:TLS}});
assert.equal(pendingSockets.get(next).host,"sample.invalid");
assert.equal(pendingSockets.get(next).address,"sample.invalid");
custom.close();
assert.throws(()=>new HTTPClient({host:"sample.invalid\r\nX: no"}),RangeError);
assert.throws(()=>new HTTPClient({host:"sample.invalid",socket:{io:TLS,tls:{host:"other.invalid"}}}),RangeError);
assert.equal(pendingSockets.size,0);
console.log("PASS independent simultaneous credit, echo, close and DNS/SNI forwarding (mock transport)");
