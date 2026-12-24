export interface Profile {
  sampleRate?:48000;
  channels?:2;
  bitsPerSample?:16;
  audioType?:"LPCM";
  format?:"buffer";
  target?:unknown;
}
export interface Stream {
  readonly sampleRate:48000;
  readonly channels:2;
  readonly bitsPerSample:16;
  readonly audioType:"LPCM";
  format:"buffer";
  target?:unknown;
  start():void;
  stop(options?:{flush?:boolean}):void;
  close():void;
}
interface AudioIn extends Stream {
  read(length?:number):ArrayBuffer|undefined;
  read(destination:ArrayBuffer|ArrayBufferView):number|undefined;
}
declare const AudioIn: {
  new(options?: Profile & {onReadable?:null|((this:AudioIn,bytes:number,frames:number)=>void)}):AudioIn;
};
export default AudioIn;
