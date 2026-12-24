import { sensorWorker } from "./worker-declaration.ts";
import { defineHostConfig } from "@pocketjs/framework/host-config";
import { hil } from "../../hil6/host.ts";
import { withNetwork } from "./host.ts";
import base from "../pocket.host.config.ts";
export default defineHostConfig({ host: withNetwork().compose({modules:[hil]}), app: {...base.app, entry:"hil6-client.tsx", worker:sensorWorker} });
