import { sensorWorker } from "./worker-declaration.ts";
import { defineHostConfig } from "@pocketjs/framework/host-config";
import { withNetwork } from "./host.ts";
import base from "../pocket.host.config.ts";
export default defineHostConfig({ host: withNetwork(), app: {...base.app, entry:"worker-client.tsx", worker:sensorWorker} });
