import { createSignal } from "solid-js";
import { mount } from "@pocketjs/framework/solid";
import { Text, View } from "@pocketjs/framework/solid/components";

const host = globalThis as any;
const [state, show] = createSignal("Tap to start");
const [busy, setBusy] = createSignal(false);
host.__voiceUI = (text:string, active:boolean) => {
  show(text);
  setBusy(active);
};
function record() {
  if (!busy() && host.__hilTap()) host.__voiceUI("Recording...", true);
}

function VoiceScreen() {
  return (
    <View class="w-full h-full bg-orange-500 flex-col items-center justify-center gap-3">
      <View debugName="StackchanFace" class="w-40 h-16 rounded-xl bg-black items-center justify-center flex-col gap-3">
        <View class="flex-row gap-8">
          <View class="w-3 h-3 rounded-full bg-white" />
          <View class="w-3 h-3 rounded-full bg-white" />
        </View>
        <View class="w-8 h-1 rounded-full bg-white" />
      </View>
      <View debugName="VoiceButton" class="w-56 h-14 rounded-xl bg-slate-950 items-center justify-center active:bg-slate-700" focusable onPress={record}>
        <Text class="text-base text-white">{busy() ? state() : "REC + PLAY"}</Text>
      </View>
      <Text class="text-sm text-black">{busy() ? "Please wait" : state()}</Text>
      <Text class="text-xs text-black">1s record / 1s playback</Text>
    </View>
  );
}
mount(() => <VoiceScreen />);
