import { defineNativeModule } from "@pocketjs/targets";
import { cores3, cores3Bsp } from "../index.ts";

export const sensors = defineNativeModule({
  id: "k151-sensor-input",
  root: import.meta.dir,
  depends: [cores3Bsp],
  espIdf: { components: ["../../provider/k151_io"], requires: ["k151_io"] },
  hooks: { headers: ["k151_io.h"], onGuestReady: "k151_io_install" },
});

export function withSensors() {
  return cores3.compose({ mode: "js", modules: [sensors] });
}
