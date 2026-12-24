// SPDX-License-Identifier: MIT
// Adapted from @pocketjs/targets 0.2.0 m5stack-stopwatch.
import { createEspIdfBoardTarget, defineNativeModule } from "@pocketjs/targets";

export const cores3Bsp = defineNativeModule({
  id: "k151-bsp",
  root: import.meta.dir,
  espIdf: { components: ["../bsp"], requires: ["bsp"] },
});

export const cores3Host = defineNativeModule({
  id: "k151-host",
  root: import.meta.dir,
  depends: [cores3Bsp],
  espIdf: { requires: ["freertos", "heap", "esp_timer", "log"] },
  bridge: { fields: ["pointerX", "pointerY", "pointerDown"] },
});

export const cores3 = createEspIdfBoardTarget({
  id: "m5stack-cores3",
  title: "M5StackChan K151 (CoreS3, 320x240)",
  chip: "esp32s3",
  root: import.meta.dir,
  defaultMode: "js",
  supportedModes: ["js", "aot"],
  baseModules: [cores3Host],
  partitions: "partitions.csv",
  sdkconfigDefaults: ["sdkconfig.defaults"],
  mainEntry: "main.c",
  defaultAotImages: "in-place",
  defaultAotTextureBudget: 1024 * 1024,
});
export default cores3;
