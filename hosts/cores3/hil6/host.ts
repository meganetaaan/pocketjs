import { defineNativeModule } from "@pocketjs/targets";
import { network } from "../target/net/host.ts";

export const hil = defineNativeModule({
  id: "k151-hil",
  root: import.meta.dir,
  hooks: {headers: ["k151_hil.h"], onGuestReady: "k151_hil_install"},
  depends: [network],
  espIdf: { components: ["../hil4/k151_hil"], requires: ["k151_hil"] },
});
