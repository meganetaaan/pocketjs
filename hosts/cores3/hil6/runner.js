// The app task owns the frame loop. USB commands never evaluate source.
export function install(host, network, voice, pins) {
  const render = host.frame;
  let active;
  const names = ["", "NET", "VOICE", "PINS"];
  const fields = [
    [],
    "online clock dns tls http content status bytes wire error".split(" "),
    "bytes played peak rms clip silence drained muted cleanup under over cancelled timeout".split(" "),
    "rise fall both stale uart bytes idle error".split(" "),
  ];
  host.frame = (...args) => {
    const mode = host.__hilAction();
    if (mode || active) {
      const now = host.__hilMillis();
      if (!active && mode < 0) {
        host.__hilDone();
        host.__voiceUI?.("Retry", false);
      }
      if (!active && (mode === 1 || mode === 2 || mode === 3)) {
        const job = active = {mode, start:now, last:now, frames:0, gap:0};
        const finish = (ok, metrics) => {
          if (job !== active || job.result) return;
          const result = {ok:ok ? 1 : 0};
          for (const key of fields[mode]) {
            const value = metrics[key];
            if (Number.isFinite(value)) result[key] = Math.round(value);
          }
          job.result = result;
        };
        const progress = text => host.__voiceUI?.(text, true);
        progress(mode !== 2 ? "Checking..." : "Recording...");
        try { job.step = (mode === 1 ? network : mode === 3 ? pins : voice)(now, finish, progress); }
        catch { job.result = {ok:0, failed:1}; }
      }
      if (active) {
        const job = active;
        job.frames++;
        job.gap = Math.max(job.gap, now-job.last);
        job.last = now;
        if (!job.result) {
          try { job.step(now, mode !== job.mode); }
          catch {
            try { job.step(now, true); } catch {}
            job.result = {ok:0, failed:1};
          }
        }
        if (job.result) {
          const elapsed = host.__hilMillis()-job.start;
          const gap = Math.ceil(Math.max(job.gap, elapsed-(now-job.start)));
          const report = {...job.result, frames:job.frames, elapsed_ms:Math.ceil(elapsed),
            gap_ms:gap, ui:Number(job.frames >= 2 && gap <= 100)};
          if (mode !== job.mode) report.ok = 0;
          active = undefined;
          host.__hilDone();
          host.__voiceUI?.(job.mode === 3 ? (report.ok ? "Done" : "Retry") : job.mode === 1 ? (report.ok ? "Online" : "Check Wi-Fi") :
            report.ok ? "Done - tap again" : report.silence ? "Too quiet" :
            report.clip ? "Too loud" : "Retry", false);
          console.log("HIL4 RESULT " + names[job.mode] + " " + JSON.stringify(report));
        }
      }
    }
    return render(...args);
  };
}
