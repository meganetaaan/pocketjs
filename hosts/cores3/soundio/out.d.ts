import type {Stream,Profile} from "./in.js";
interface AudioOut extends Stream {
  volume:number;
  write(data:ArrayBuffer|ArrayBufferView):void;
}
declare const AudioOut: {
  new(options?: Profile & {onWritable?:null|((this:AudioOut,bytes:number,frames:number)=>void)}):AudioOut;
};
export default AudioOut;
