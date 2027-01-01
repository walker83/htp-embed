#!/usr/bin/env bash
# extract-libs.sh — collect the 10 Android (bionic) runtime libs htp-embed needs.
#
# These are proprietary Qualcomm/Google binaries and are NOT redistributed here.
# They are extracted from the Google AI Edge Gallery APK (free, Play Store), which
# ships bionic builds of the QNN HTP stack + LiteRT Qualcomm dispatch for SM8650.
#
#   usage: ./scripts/extract-libs.sh <gallery.apk> [dst_dir]
#   (get the APK: apkeep/apkeep.py -a com.google.ai.edge.gallery -d apkpure gallery.apk,
#    or install the app on any Android 12+ device and copy the APK out)
set -euo pipefail

APK="${1:?usage: extract-libs.sh <gallery.apk> [dst_dir]}"
DST="${2:-$HOME/htp-embed/lib}"
mkdir -p "$DST"

# filename -> md5 (as shipped in the Gallery APK build this project was validated on)
declare -A PIN=(
  [libLiteRtDispatch_Qualcomm.so]=de329ec9bdebb202e72940b98320ff69
  [libQnnHtp.so]=a6475202655c890169de2db047c90c98
  [libQnnHtpV75Skel.so]=8a51f8267e2eea4f0f3c1916cd996d75
  [libQnnHtpV75Stub.so]=aba57673fde5c9710bc81b80825c1be0
  [libQnnSystem.so]=50b5240cdfae20882b8dcad05ddfd565
  [liblitert-lm.so]=c9fda10d5515f7e79b493c91f2a61d17
  [libvmmem.so]=53e71d10989fc08219f6e34c74288979
  [vendor.qti.hardware.dsp@1.0.so]=8ebc07bcbaf9728606f6d600cb1e5701
)

WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
unzip -q -o "$APK" 'lib/arm64-v8a/*' -d "$WORK"

fail=0
for name in "${!PIN[@]}"; do
  src="$WORK/lib/arm64-v8a/$name"
  if [ ! -f "$src" ]; then
    # some builds nest under a per-SoC folder
    src=$(find "$WORK/lib" -name "$name" | head -1)
  fi
  if [ -z "${src:-}" ] || [ ! -f "$src" ]; then
    echo "MISSING in APK: $name"; fail=1; continue
  fi
  cp "$src" "$DST/$name"
  if ! echo "${PIN[$name]}  $DST/$name" | md5sum -c - 2>/dev/null; then
    echo "WARN md5 differs for $name (different Gallery build?)."
    echo "      It may still work — pin is from the build validated on SM8650/v75."
  fi
done

# libcdsprpc.so comes from the DEVICE itself (not the APK):
VENDOR=/vendor/lib64/libcdsprpc.so
if [ -r "$VENDOR" ] && command -v adb >/dev/null 2>&1; then
  echo "libcdsprpc.so: pull from your own device:  adb pull /vendor/lib64/libcdsprpc.so $DST/"
elif [ -r "$VENDOR" ]; then
  cp "$VENDOR" "$DST/libcdsprpc.so" && echo "copied vendor libcdsprpc.so (running on-device?)"
else
  echo "libcdsprpc.so: copy from the target device: adb pull /vendor/lib64/libcdsprpc.so $DST/"
  echo "  reference md5 (Z Flip 6 stock): 2d444edc960f7d3a0256630c2292afdd"
fi

[ "$fail" = 0 ] || { echo "some libs missing — APK layout changed? inspect with: unzip -l $APK | grep arm64"; exit 1; }
echo "libs staged in $DST"
