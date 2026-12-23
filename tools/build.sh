#!/usr/bin/env bash
# Build the receiver from a pinned ESP-SDR revision in build/. The source checkout stays untouched.
# Run inside an ESP-IDF 6.2 shell with the esp32c3 tools installed.
set -euo pipefail
cd "$(dirname "$0")/.."
root="$PWD"
sdr="${ESP_SDR:-$root/build/vendor/esp-sdr}"
revision=$(cat firmware/upstream-commit.txt)
if [[ ! -d "$sdr" ]]; then
    mkdir -p "$(dirname "$sdr")"
    git clone --no-checkout https://github.com/ESPARGOS/esp-sdr.git "$sdr"
    git -C "$sdr" checkout --detach "$revision"
    git -C "$sdr" submodule update --init components/esp-dsp
fi
dsp=$(git -C "$sdr" rev-parse "$revision:components/esp-dsp")
out="$root/build/esp-sdr"
rm -rf "$out"
mkdir -p "$out"
git -C "$sdr" archive "$revision" | tar -xf - -C "$out"
git -C "$sdr/components/esp-dsp" archive "$dsp" | tar -xf - -C "$out/components/esp-dsp"
patch -s -d "$out" -p1 < firmware/esp-sdr.patch
cp firmware/src/* "$out/main/targets/esp32c3/"
cd "$out"
idf.py -DIDF_TARGET=esp32c3 build
# One image for a blank board, from the offsets and flash settings that the build recorded.
(cd build && python -m esptool --chip esp32c3 merge-bin --output c3-elrs-rx-full.bin @flash_args)
echo "Application image: $out/build/esp_sdr.bin"
echo "Full image:        $out/build/c3-elrs-rx-full.bin"
