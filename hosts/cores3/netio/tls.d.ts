import TCP, {type TCPOptions} from "./tcp.js";
export interface TLSOptions {
  host: string;
  verify?: true;
  minimumVersion?: "TLSv1.2";
  maximumVersion?: "TLSv1.2";
}
export default class TLS extends TCP {
  constructor(options: TCPOptions & {tls: TLSOptions});
}
