import {readFileSync, realpathSync} from "node:fs";
import {dirname, resolve} from "node:path";
import type {BunPlugin} from "bun";

function bindings(file: string, entries: unknown) {
  const result = new Map<string,string>();
  if (entries === undefined) return result;
  if (!entries || typeof entries !== "object" || Array.isArray(entries))
    throw Error("Invalid embedded bindings");
  for (const [id, source] of Object.entries(entries)) {
    if (!/^embedded:(provider|io|network)\/[a-z0-9_-]+(\/[a-z0-9_-]+)*$/.test(id) ||
        typeof source !== "string" || !/^\.\.?\//.test(source))
      throw Error("Invalid embedded binding " + id);
    result.set(id, realpathSync(resolve(dirname(file), source)));
  }
  return result;
}

// The host selects bindings. Only explicitly shared entry files can cross domains.
export function embedded(domain: "ui" | "worker"): BunPlugin {
  const file = process.env.POCKETJS_EMBEDDED_MANIFEST;
  const manifest = file ? JSON.parse(readFileSync(file,"utf8")) : {};
  const allowed = bindings(file ?? "", manifest[domain]);
  const denied = new Set<string>();
  if (file && domain === "worker") {
    for (const path of bindings(file, manifest.ui).values()) denied.add(path);
    for (const path of allowed.values()) denied.delete(path);
  }
  return {name:"embedded-" + domain, setup(build) {
    build.onResolve({filter:/^embedded:/}, ({path}) => {
      const source = allowed.get(path);
      if (!source) throw Error("Unavailable in " + domain + ": " + path);
      return {path:source};
    });
    // Check the resolved file so extension lookup, alternate paths and symlinks
    // cannot import a UI-only entry. Leave loading to Bun or subsequent plugins.
    if (denied.size) build.onLoad({filter:/.*/, namespace:"file"}, ({path}) => {
      if (denied.has(realpathSync(path))) throw Error("UI-only embedded binding: " + path);
      return undefined;
    });
  }};
}
