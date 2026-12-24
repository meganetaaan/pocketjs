import HTTPClient from "embedded:network/http/client";
import TLS from "embedded:io/socket/tcp/tls";

export function network(start, finish) {
  const metrics = {online: 0, clock: 0, dns: 0, tls: 0, http: 0, content: 0,
    status: 0, bytes: 0, wire: 0, error: 0};
  let client, id, result, finished = false, expected, body = "";

  // Socket callbacks only retire the request. The frame owner decides
  // cancellation and expiry before publishing the result to the application.
  function retire(code) {
    if (result !== undefined) return;
    result = code;
    client?.close();
  }

  function open(previous) {
    client = new HTTPClient({
      host: "example.com",
      socket: {io: TLS, timeout: 15000, tls: {verify: true}},
      onError() { retire(4); }
    });
    id = globalThis.__k151Https().id;
    if (!id || id === previous) return retire(8);
    client.request({
      method: "GET", path: "/",
      headers: new Map([["accept-encoding", "identity"]]),
      onHeaders(status, headers) {
        metrics.status = Number.isInteger(status) && status >= 100 && status <= 599 ? status : 0;
        metrics.http = Number(metrics.status === 200);
        if (!metrics.http || !/^text\/html(?:\s*;|$)/i.test(headers.get("content-type") ?? "") ||
            (headers.get("content-encoding") ?? "identity").toLowerCase() !== "identity")
          return retire(5);
        const length = headers.get("content-length");
        if (headers.has("transfer-encoding")) {
          if (length !== undefined || headers.get("transfer-encoding").toLowerCase() !== "chunked")
            return retire(5);
        } else {
          if (!/^[0-9]+$/.test(length)) return retire(5);
          expected = Number(length);
          if (!expected || expected > 4096) return retire(6);
        }
      },
      onReadable(count) {
        if (result !== undefined) return;
        if (!Number.isInteger(count) || count < 1 || metrics.bytes + count > 4096) return retire(6);
        const bytes = new Uint8Array(this.read(count));
        if (bytes.length !== count) return retire(4);
        metrics.bytes += count;
        for (const byte of bytes) body += String.fromCharCode(byte);
      },
      onDone(error) {
        if (error || (expected !== undefined && metrics.bytes !== expected)) return retire(4);
        metrics.content = Number(body.includes("<title>Example Domain</title>") &&
                                 (body.includes("<h1>Example Domain</h1>") ||
                                  /<p>[^<]*documentation examples[^<]*<\/p>/i.test(body)));
        retire(metrics.content ? 0 : 7);
      }
    });
  }

  return function step(now, cancel) {
    if (finished) return;
    let code;
    try {
      metrics.online = Number(globalThis.__stationState() === 500);
      const progress = globalThis.__k151Https();
      metrics.clock = Number(!!progress.clock);
      if (cancel) code = 2;
      else if (!metrics.online) code = 1;
      else if (!Number.isFinite(now - start) || now < start || now - start >= 25000) code = 3;
      else if (!client) {
        if (metrics.clock) open(progress.id);
        return;
      } else if (!id || progress.id !== id) code = 8;
      else {
        metrics.dns = Number(!!progress.dns);
        metrics.tls = Number(!!progress.tls);
        metrics.wire = progress.wire;
        if (metrics.wire > 8192) code = 6;
        else if (result === undefined) return;
        else if (result) code = result;
        else code = metrics.dns && metrics.clock && metrics.tls && metrics.http &&
          metrics.content && metrics.wire >= metrics.bytes ? 0 : 8;
      }
    } catch {
      code = 4;
    }
    finished = true;
    retire(code);
    metrics.error = code;
    finish(code === 0, metrics);
  };
}
