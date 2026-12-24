import { count, tap } from "./app";
import { Text, View } from "@pocketjs/framework/solid/components";


export default function App() {
  return (
    <View class="w-full h-full bg-orange-500 flex-col items-center justify-center gap-3">
      <View debugName="StackchanFace" class="w-40 h-20 rounded-xl bg-black items-center justify-center flex-col gap-3">
        <View class="flex-row gap-8">
          <View class="w-3 h-3 rounded-full bg-white" />
          <View class="w-3 h-3 rounded-full bg-white" />
        </View>
        <View class="w-8 h-1 rounded-full bg-white" />
      </View>
      <View debugName="TapScene" class="w-40 h-10 rounded-lg bg-slate-950 items-center justify-center active:bg-slate-700" focusable onPress={() => tap()}>
        <Text class="text-sm text-white">Tap me!</Text>
      </View>
      <Text class="text-xs text-black">{"Taps: " + count()}</Text>
    </View>
  );
}
