import { defineNativeModule } from "@pocketjs/targets";
import { cores3 } from "../index.ts";

export const audio = defineNativeModule({
  id: "k151-audio",
  root: import.meta.dir,
  espIdf: {components:["../../soundio/k151_audio"], requires:["k151_audio"]},
  hooks: {
    headers:["k151_audio.h"],
    onGuestReady:"k151_audio_install",
  },
});
export function withAudio() {
  return cores3.compose({mode:"js", modules:[audio]});
}
