import { defineHostConfig } from "@pocketjs/framework/host-config";
import cores3 from "./index.ts";

export default defineHostConfig({
  host: cores3.compose({ mode: "aot" }),
  app: {
    id: "dev.stackchan.cores3",
    title: "K151 Touch",
    version: "0.1.0",
    entry: "main.tsx",
    output: "k151",
    framework: "solid",
    aot: true,
    model: "compiled",
    viewport: { fixed: { logical: [320, 240], presentation: "native" } },
    features: ["input.touch", "text.glyphs.baked"],
    tickHz: 30,
  },
});
