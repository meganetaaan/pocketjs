import AudioIn from "embedded:io/audio/in";
import AudioOut from "embedded:io/audio/out";

const length = 48000 * 4;
const chunk = 4800;

export function voice(now, finish, progress) {
  const start = now;
  const blocks = [];
  let input, output, read = 0, sent = 0, next = 0;
  let stopped = false, complete = false, cancelled = 0, timeout = 0, failed = false;
  let closedAt;

  function close() {
    if (stopped) return;
    stopped = true;
    for (const stream of [input, output]) {
      try { stream?.close(); } catch { failed = true; }
    }
    for (const block of blocks) block?.fill(0);
    blocks.length = 0;
  }

  function write(credit) {
    while (next < blocks.length && blocks[next].length <= credit) {
      const block = blocks[next];
      output.write(block);
      sent += block.length;
      credit -= block.length;
      block.fill(0);
      blocks[next++] = undefined;
    }
  }

  function fail() {
    failed = true;
    close();
  }

  try {
    input = new AudioIn({onReadable(bytes) {
      if (stopped || read === length) return;
      try {
        while (bytes && read < length) {
          const size = Math.min(bytes, chunk, length - read);
          const block = new Uint8Array(input.read(size));
          blocks.push(block);
          if (block.length !== size) throw Error("short input");
          bytes -= size;
          read += size;
        }
        if (read === length) {
          input.stop({flush:true});
          input.close();
          write(globalThis.__audioReady());
          output.start();
          progress?.("Playing...");
        }
      } catch { fail(); }
    }});
    output = new AudioOut({onWritable(credit) {
      if (stopped) return;
      try { write(credit); } catch { fail(); }
    }});
    output.volume = 0.125;
    input.start();
  } catch { fail(); }

  return function step(now, cancel) {
    if (complete) return;
    if (cancel) cancelled = 1;
    if (now - start >= 5000) timeout = 1;
    if (timeout || cancelled) close();
    let status;
    try { status = input && globalThis.__voiceStatus(); } catch { fail(); }
    if (!status && !stopped) return;
    close();
    closedAt ??= now;
    if (input && !status && now - closedAt < 1000) return;
    complete = true;
    const {bytes=0, played=0, peak=0, energy=0, clip=0, drained=0,
      muted=0, cleanup=0, under=0, over=0} = status ?? {};
    const rms = bytes ? Math.round(Math.sqrt(energy / (bytes / 2))) : 0;
    const silence = +(rms < 8);
    if (status?.timeout) timeout = 1;
    const ok = !failed && !timeout && !cancelled && !silence && !clip && !under && !over &&
      read === length && sent === length && bytes === length && played === length &&
      drained === 1 && muted === 1 && cleanup === 1;
    finish(ok, {bytes,played,peak,rms,clip,silence,drained,muted,cleanup,under,over,cancelled,timeout});
  };
}
