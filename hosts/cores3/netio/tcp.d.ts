export type ByteSource = ArrayBuffer | ArrayBufferView;
export interface SocketError extends Error { code?: number }
export interface TCPOptions {
  address: string;
  port: number;
  timeout?: number;
  format?: "number" | "buffer";
  noDelay?: false;
  target?: unknown;
  onReadable?(this: TCP, count: number): void;
  onWritable?(this: TCP, count: number): void;
  onError?(this: TCP, error: SocketError): void;
}
export default class TCP {
  constructor(options: TCPOptions);
  target?: unknown;
  readonly remoteAddress: string | undefined;
  readonly remotePort: number | undefined;
  format: "number" | "buffer";
  read(): number | ArrayBuffer | undefined;
  read(length: number): number | ArrayBuffer | undefined;
  read(destination: ByteSource): number | undefined;
  write(data: number | ByteSource, options?: {more?: boolean, byteLength?: number}): number;
  close(): void;
}
