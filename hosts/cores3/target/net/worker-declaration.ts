import type { WorkerDeclarationSource } from "@pocketjs/framework/host-config";

export const sensorWorker: WorkerDeclarationSource = {
  entry: "worker.ts",
  nodes: [],
  channels: [
    { name: "request", kind: "ring", direction: "ui-to-worker", recordBytes: 2, capacity: 4 },
    { name: "result", kind: "ring", direction: "worker-to-ui", recordBytes: 5, capacity: 4 },
  ],
};
