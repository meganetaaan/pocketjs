import { pollPins } from "../../gpio/native/poll.js";
const runtime = globalThis as any;
const renderFrame = runtime.frame;
runtime.frame = (...args: any[]) => {
  pollPins();
  return renderFrame(...args);
};
