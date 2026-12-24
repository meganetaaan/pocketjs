/// <reference path="./embedded.d.ts" />
import "../main.tsx";
export {default as AudioIn} from "embedded:io/audio/in";
export {default as AudioOut} from "embedded:io/audio/out";
import TCP from "embedded:io/socket/tcp";
import TLS from "embedded:io/socket/tcp/tls";
import HTTPClient from "embedded:network/http/client";

// No automatic connection. Replace this entry with the consuming app.
import WiFi from "embedded:network/interface/wifi";
export { WiFi, TCP, TLS, HTTPClient };
import "../io/events.ts";
