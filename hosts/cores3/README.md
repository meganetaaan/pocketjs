# CoreS3 / K151 experimental ESP-IDF host

The default net profile mounts a Solid touch app and exercises a separate
QuickJS worker with bounded request/result rings and a restart. It reads
the onboard sensor at 0x68. Use only on a compatible board. No automatic
Wi-Fi association, USB test commands or microphone test in this profile.

## Try PocketUI Gallery

The [CoreS3 config](../../apps/pocketui/cores3.config.ts) runs the
[existing gallery](../../apps/pocketui/main.tsx) on one 320x240 panel at
30 Hz. No network or jumper is required. The original config is unchanged.

Use the repository build dependencies, Bun, PocketJS 0.18 CLI, ESP-IDF 6.1
and ESP Rust. Install board dependencies in hosts/cores3. Start at the
repository root with both toolchains active.

```sh
export POCKETJS_ROOT="$PWD"
export POCKETJS_FRAMEWORK_ROOT="$PWD"
export PATH="$PWD/hosts/cores3/node_modules/.bin:$PATH"
cd apps/pocketui
pocket compile --config cores3.config.ts --output dist/gallery.pkb
pocket build --config cores3.config.ts --bundle dist/gallery.pkb --out ../../hosts/cores3/native-gallery
```

These commands build the app image without flashing. Flashing replaces
the current app. The .pkb file alone cannot be flashed as firmware.

Switch themes, tap **Default** and look for a toast, then scroll to inspect
the controls. Wi-Fi and Sound switches update local UI state. They do not
connect to an access point or enable the microphone.

## Build the JS client

Use the PocketJS 0.18 toolchain, Bun and the repository's framework build
dependencies. Install this directory's package dependencies alongside the
board sources. Run from the repository root in a POSIX shell.

```sh
export POCKETJS_ROOT="$PWD"
export POCKETJS_FRAMEWORK_ROOT="$PWD"
cd hosts/cores3
export PATH="$PWD/node_modules/.bin:$PATH"
export POCKETJS_EMBEDDED_MANIFEST="$PWD/target/net/embedded.json"
bun resolve.ts
cd target/net
pocket check --config pocket.host.config.ts
pocket compile --config pocket.host.config.ts --output dist/client.pkb
# With the ESP-IDF 6.1 and ESP Rust toolchains active:
pocket build --config pocket.host.config.ts --bundle dist/client.pkb --out ../../native
```

The manifest selects concrete modules at bundle time. Only the provider,
I2C and SMBus entries are exposed to the worker. The manifest is trusted
build input, not a sandbox for untrusted application code. The declarations
in embedded.d.ts are for type checking. The host task owns UI QuickJS calls.
Native queues and audio DMA can progress independently, but long JS handlers
can still delay callbacks and exhaust bounded buffers.

## Optional bench profile

Use hil6.config.ts instead of pocket.host.config.ts in a separate build
directory. Set CORES3_HIL_MAC to the board's 12 hexadecimal eFuse MAC digits
without separators for that build only. The value is compiled into the test
firmware. Never distribute it or commit build output. Unset the variable
and use a fresh build directory for normal builds.

The REC + PLAY button captures one second into RAM and plays it locally.
Use only with consent. The USB protocol in hil4/k151_hil/client.c is intended
for a trusted local bench. The board identity check is not authentication.
Keep credentials out of logs. Never request the pin test with peripherals
attached. It requires only a G1 to G2 jumper installed with power off.
The HTTPS probe uses the fixed destination in hil6/network.js. It requires
a network and checks the response separately from connection readiness.
The Moddable HTTP client in https/ retains its LGPL notice and license files.

## Host tests

From this folder, with Node.js 24 and a C11 compiler:

```sh
set -e
for file in wifi/test.mjs netio/test.js hil6/*-test.mjs; do node "$file"; done
tmp=$(mktemp -d)
for file in bsp/tests/sensor.c bsp/tests/touch.c target/tests/touch.c aot5/uart-test.c; do
  cc -std=c11 "$file" -o "$tmp/test"
  "$tmp/test"
done
```

These tests use mocks. They do not prove physical I/O or external connectivity.

## Optional AOT experiment

The compiler changes assume fixed board options and a matching C ABI.
They are intentionally separate from the default compiler. In a disposable
checkout run `git apply --check hosts/cores3/aot5/compiler.patch` from the
repository root, then apply it there. Use that checkout as the compiler root.
Use a copy of target/ beside hal/, replace app.ts with aot5/app.ts and copy
aot5/sensor.d.ts alongside it. Add esp_driver_uart, esp_driver_ledc,
esp_driver_gpio and soc to cores3Host requirements in index.ts. Append
aot4/sample.h, aot4/bridge.c, aot5/bridge.c, aot5/uart.c and aot5/pwm.c
in that order to the copy of main.c. Run
`pocket compile --config pocket.aot.config.ts --aot --out dist/aot` and
`pocket build --config pocket.aot.config.ts --aot-dir dist/aot --out ../native`
from the copied target. The Si12T decoder can be regenerated with
aot4/extract.py and the exact driver revision it checks. Digital and PWM use
fixture pins 100 and 101. This does not provide arbitrary JS execution,
a general ECMA-419 implementation or physical GPIO coverage in AOT.
