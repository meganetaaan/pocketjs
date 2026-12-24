import { defineHostConfig } from "@pocketjs/framework/host-config";
import board from "../../hosts/cores3/target/pocket.host.config.ts";
import gallery from "./pocket.host.config.ts";

// One fixed panel. Only declare inputs provided by the CoreS3 host.
export default defineHostConfig({
  host: board.host,
  app: {
    ...board.app,
    id: gallery.app.id,
    title: gallery.app.title,
    entry: gallery.app.entry,
  },
});
