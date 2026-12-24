import { defineNativeModule } from "@pocketjs/targets";
import { sensors } from "../io/host.ts";
import { audio } from "../sound/host.ts";
import { cores3 } from "../index.ts";

export const network = defineNativeModule({
  id: "k151-net",
  root: import.meta.dir,
  espIdf: {
    components: ["../../netio/k151_net"],
    requires: ["k151_net"],
    sdkconfig: [
      "CONFIG_ESP_WIFI_NVS_ENABLED=n",
      "CONFIG_ESP_PHY_CALIBRATION_AND_DATA_STORAGE=n",
      "CONFIG_ESP_PHY_INIT_DATA_IN_PARTITION=n",
      "CONFIG_MBEDTLS_CERTIFICATE_BUNDLE=y",
      "CONFIG_LWIP_NETIF_LOOPBACK=y",
      "CONFIG_MBEDTLS_HAVE_TIME_DATE=y",
      "CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC=y",
    ],
  },
  hooks: {
    headers: ["k151_net.h"],
    init: "k151_net_init",
    onGuestReady: "k151_net_install",
  },
});

export const runtime = defineNativeModule({
  id: "k151-worker",
  root: import.meta.dir,
  depends: [sensors],
  espIdf: {components:["../../runtime4/k151_worker"], requires:["k151_worker"]},
  hooks: {headers:["k151_worker.h"], onGuestReady:"worker_install", beforeFrame:"worker_frame"},
});

export function withNetwork() {
  return cores3.compose({ mode: "js", host:"net/runtime.host.json", modules: [network, sensors, audio, runtime] });
}
