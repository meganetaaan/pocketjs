/// <reference path="./embedded.d.ts" />
import "./voice-screen.tsx";
import "../io/events.ts";
import { runWorker } from "./worker-ui.ts";
import { install } from "../../hil6/runner.js";
import { network } from "../../hil6/network.js";
import { voice } from "../../hil6/voice.js";

// Worker restores the previous frame function when its probe ends.
import { pins } from "../../hil6/pins.js";
install(globalThis, network, voice, pins);
runWorker(false);
