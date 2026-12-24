import TCP, {type ByteSource, type SocketError} from "./tcp.js";
import TLS, {type TLSOptions} from "./tls.js";

export interface Request {
  read(length?: number): ArrayBuffer | undefined;
  read(destination: ByteSource): number | undefined;
  write(data: ByteSource): number;
}
export interface RequestOptions {
  method?: string;
  path?: string;
  headers?: Map<string, string>;
  headersMask?: string[];
  onHeaders?(this: Request, status: number, headers: Map<string,string>, text: string): void;
  onReadable?(this: Request, count: number): void;
  onWritable?(this: Request, count: number): void;
  onDone?(this: Request, error: SocketError | null): void;
}
export interface HTTPOptions {
  host: string;
  port?: number;
  target?: unknown;
  socket?: {io: typeof TCP; timeout?: number} | {io: typeof TLS; tls?: Partial<TLSOptions>; timeout?: number};
  dns?: {io: new (...args:any[]) => {resolve(options: {
    host:string;
    onResolved(host:string, address:string): void;
    onError(error:Error): void;
  }): void}};
  onError?(this: HTTPClient, error: SocketError): void;
}
export default class HTTPClient {
  constructor(options: HTTPOptions);
  target?: unknown;
  format: "buffer";
  close(): void;
  request(options: RequestOptions): Request;
}
