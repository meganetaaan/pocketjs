import {embedded} from "../../tools/embedded.ts";
import assert from "node:assert/strict";
const manifest = await Bun.file(process.env.POCKETJS_EMBEDDED_MANIFEST!).json();
for (const domain of ["ui","worker"] as const) {
  for (const id of [...Object.keys(manifest.ui), "embedded:io/missing", "embedded:io/../provider/builtin"]) {
    const result = await Bun.build({
      entrypoints:["test:entry"], target:"browser", throw:false,
      plugins:[embedded(domain),{name:"test-entry",setup(b) {
        b.onResolve({filter:/^test:entry$/},()=>({path:"entry",namespace:"test"}));
        b.onLoad({filter:/.*/,namespace:"test"},()=>({contents:'import * as module from "' + id + '"; console.log(module)',loader:"js"}));
      }}]
    });
    assert.equal(result.success,Object.hasOwn(manifest[domain],id),id+" "+result.logs.join());
    console.log(domain,id,result.success?"bound":"denied");
  }
}
