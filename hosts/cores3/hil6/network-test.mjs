import assert from "node:assert/strict";
import {registerHooks} from "node:module";

const files = new Map([
  ["embedded:network/http/client","http.js"],
  ["embedded:io/socket/tcp/tls","tls.js"],
  ["timer","timer.js"],
]);
registerHooks({resolve(name,ctx,next) {
  if (!files.has(name)) return next(name,ctx);
  return {url:new URL("../netio/" + files.get(name),import.meta.url).href,shortCircuit:true};
}});
const {network} = await import("./network.js");
const html = "<title>Example Domain</title><h1>Example Domain</h1>";
const response = (body = html, code = 200) =>
  "HTTP/1.1 " + code + " OK\r\nContent-Type: text/html; charset=UTF-8\r\nContent-Length: " +
  body.length + "\r\n\r\n" + body;

let serial = 0;
function run(options, expected) {
  let progress = {id:0,clock:options.clock ?? true,wire:0}, active = false;
  let output = "", input = options.input ?? response(), done = 0, report;
  globalThis.__stationState = (...args) => {
    assert.equal(args.length,0);
    return options.offline || (active && options.drop) ? 200 : 500;
  };
  globalThis.__k151Https = () => ({...progress,id:progress.id + (options.stale && output ? 1 : 0)});
  globalThis.__k151Open = (...args) => {
    assert.deepEqual(args,[443,"example.com",15000,"example.com"]);
    assert(!active);
    active = true;
    return progress.id = ++serial;
  };
  globalThis.__k151Close = id => {
    assert(active && id === progress.id);
    active = false;
  };
  globalThis.__k151Write = (id,data) => {
    assert(active && id === progress.id);
    output += Buffer.from(data).toString("ascii");
    return 384 - output.length;
  };
  globalThis.__k151Poll = (id,pull) => {
    assert(active && id === progress.id);
    if (options.fail) return {state:"error",error:1,writable:0};
    progress.dns = options.dns ?? true;
    progress.tls = options.tls ?? true;
    const bytes = pull && output.endsWith("\r\n\r\n") ? input.slice(0,17) : "";
    input = input.slice(bytes.length);
    progress.wire += bytes.length;
    if (progress.wire > 8192) throw RangeError("wire cap");
    return {state:"open",writable:384,data:Uint8Array.from(Buffer.from(bytes)).buffer};
  };
  const step = network(0,(ok,metrics) => {
    ++done;
    assert.equal(ok,expected === 0);
    report = metrics;
  });
  for (let i = 0; i <= 2600 && !done; ++i) {
    step(i*10,options.cancel && i === 2);
    globalThis.__k151Dispatch();
  }
  step(27000,true);
  globalThis.__k151Dispatch();
  assert.equal(done,1);
  assert(!active);
  assert.equal(report.error,expected,JSON.stringify(report));
  assert(Object.values(report).every(Number.isFinite));
  if (options.offline || !progress.clock) assert.equal(progress.id,0);
  if (!expected) {
    assert.equal(output,"GET / HTTP/1.1\r\nhost: example.com\r\naccept-encoding: identity\r\n\r\n");
    assert.equal(report.bytes,options.length ?? html.length);
    for (const key of ["online","clock","dns","tls","http","content"]) assert.equal(report[key],1);
  }
}
run({},0);
const current = "<title>Example Domain</title><body><p>For documentation examples.</p></body>";
run({input:response(current),length:current.length},0);
run({input:response("<title>Example Domain</title><p>other</p>")},7);
run({input:response("<p>documentation examples</p>")},7);
run({input:"HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nTransfer-Encoding: chunked\r\n\r\n" +
  html.length.toString(16) + "\r\n" + html + "\r\n0\r\n\r\n"},0);
run({offline:true},1);
run({drop:true},1);
run({cancel:true},2);
run({clock:false},3);
run({input:""},3);
run({fail:true},4);
run({input:response(html,302)},5);
run({input:response().replace("text/html","text/plain")},5);
run({input:response().replace("Content-Length:","Transfer-Encoding: chunked\r\nContent-Length:")},5);
run({input:response("a".repeat(4097))},6);
run({input:"HTTP/1.1 200 OK\r\nLong: "+"a".repeat(8300)},6);
run({input:response("wrong")},7);
run({stale:true},8);
run({dns:false},8);
run({tls:false},8);
console.log("PASS mock HTTPS fixed request, status, chunking, bounds, cancellation, stage evidence");
if (process.argv.includes("--live-body")) {
  const res = await fetch("https://example.com/", {
    redirect:"error", signal:AbortSignal.timeout(10000),
    headers:{"accept-encoding":"identity"},
  });
  assert.equal(res.status,200);
  assert.match(res.headers.get("content-type"),/^text\/html/i);
  let body="";
  for await (const chunk of res.body) {
    assert(body.length+chunk.byteLength<=4096);
    body+=Buffer.from(chunk).toString("latin1");
  }
  assert(/^[\x00-\x7f]+$/.test(body));
  run({input:response(body),length:body.length},0);
  console.log("PASS PC HTTPS response through ECMA parser with simulated socket, bytes",body.length);
}
