export default class WiFi {
  constructor(options?: {port?: 0; target?: unknown; onChanged?(this: WiFi, name: "connection"): void});
  target?: unknown;
  readonly connection: number;
  readonly MAC: string | undefined;
  readonly address: string | undefined;
  readonly BSSID: string | undefined;
  readonly SSID: string | undefined;
  readonly RSSI: number | undefined;
  readonly channel: number | undefined;
  close(): void;
  connect(options: {SSID: string; password?: string; channel?: number; BSSID?: string; secure?: boolean}): void;
  disconnect(): void;
  scan(options: {
    channel?: number; frequency?: 2.4; secure?: boolean;
    onFound(this: WiFi, result: {SSID: string; BSSID: string; RSSI: number; channel: number; security: string}): void;
    onComplete?(this: WiFi): void;
  }): void;
}
export function poll(): void;
