#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
ROOT="$PWD"
# Surface the failing step even when the full Actions log requires sign-in.
report_failure() {
  local status=$? line=$1
  echo "::error file=macos/build.sh,line=$line::Build failed (exit $status)"
  if [[ -f .devura/macos-build.log ]]; then
    tail -50 .devura/macos-build.log | grep -Eiv '^::error|^Test Case .* (passed|started)' | grep -Ei 'error:|failed|fatal|exception|not found|denied|invalid|cannot|undefined' | head -12 | cut -c1-400 | sed 's/%/%25/g;s/^/::error::/' || true
  fi
  exit "$status"
}
if [[ "${GITHUB_ACTIONS:-}" == true ]]; then trap 'report_failure $LINENO' ERR; fi
OUT="$ROOT/dist/macos"
WORK="$ROOT/.devura/macos-build"
TAGS=with_quic,with_utls,with_wireguard
mkdir -p "$OUT" "$WORK"
export MACOSX_DEPLOYMENT_TARGET=13.0
(cd core/macos && go test -mod=readonly -tags "$TAGS" ./...)
for pair in arm64:arm64 x86_64:amd64; do
  ARCH="${pair%%:*}"
  GOARCH_VALUE="${pair##*:}"
  mkdir -p "$WORK/$ARCH"
  (cd core/macos && CGO_ENABLED=0 GOOS=darwin GOARCH="$GOARCH_VALUE" go build -mod=readonly -trimpath -tags "$TAGS" -ldflags "-s -w" -o "$WORK/$ARCH/QarchCore" .)
  swift build -c release --arch "$ARCH" --scratch-path "$WORK/swift-$ARCH"
  BIN=$(swift build -c release --arch "$ARCH" --scratch-path "$WORK/swift-$ARCH" --show-bin-path)
  cp "$BIN/Qarch" "$WORK/$ARCH/Qarch"
done
NATIVE=$(uname -m)
export QARCH_TEST_CORE_PATH="$WORK/$NATIVE/QarchCore"
swift test --scratch-path "$WORK/tests"
APP="$OUT/Qarch.app"
# Local installs can link dist/macos/Qarch.app to the running application.
if [[ -L "$APP" ]]; then
  APP="$WORK/Qarch.app"
fi
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Helpers" "$APP/Contents/Resources/Licenses"
lipo -create "$WORK/arm64/Qarch" "$WORK/x86_64/Qarch" -output "$APP/Contents/MacOS/Qarch"
lipo -create "$WORK/arm64/QarchCore" "$WORK/x86_64/QarchCore" -output "$APP/Contents/Helpers/QarchCore"
bash macos/xray.sh "$WORK/xray-26.12.22" "$APP"
cp macos/Info.plist "$APP/Contents/Info.plist"
cp resources/qarch_brand.svg resources/qarch_globe.svg resources/qarch_world.svg "$APP/Contents/Resources/"
cp -R assets/iconsax "$APP/Contents/Resources/iconsax"
cp macos/README.md "$APP/Contents/Resources/README.md"
MODULE=$(cd core/macos && go list -m -f '{{.Dir}}' github.com/sagernet/sing-box)
cp "$MODULE/LICENSE" "$APP/Contents/Resources/Licenses/sing-box-GPL-3.0.txt"
cp core/macos/NOTICE.md "$APP/Contents/Resources/Licenses/QarchCore-NOTICE.md"
cp core/macos/LICENSE "$APP/Contents/Resources/Licenses/GPL-3.0.txt"
python3 macos/bundle_licenses.py "$APP/Contents/Resources/Licenses/modules"
git archive --format=tar.gz --prefix=Qarch/ HEAD > "$OUT/Qarch-macOS-source.tar.gz"
# Preserve module checksums, dependency provenance and the exact corresponding sources.
(cd core/macos && go version -m "$WORK/$NATIVE/QarchCore") > "$APP/Contents/Resources/Licenses/modules.txt"
mkdir -p "$WORK/Qarch.iconset"
for size in 16 32 128 256 512; do
 sips -s format png -z "$size" "$size" resources/qarch.ico --out "$WORK/Qarch.iconset/icon_${size}x${size}.png" >/dev/null
 double=$((size*2))
 sips -s format png -z "$double" "$double" resources/qarch.ico --out "$WORK/Qarch.iconset/icon_${size}x${size}@2x.png" >/dev/null
done
iconutil -c icns "$WORK/Qarch.iconset" -o "$APP/Contents/Resources/Qarch.icns"
codesign --force --sign - "$APP/Contents/Helpers/QarchCore"
HASH=$(shasum -a 256 "$APP/Contents/Helpers/QarchCore" | awk '{print $1}')
/usr/bin/plutil -insert QarchCoreSHA256 -string "$HASH" "$APP/Contents/Info.plist"
codesign --force --sign - "$APP"
codesign --verify --deep --strict "$APP"
verify_universal() {
  local arch archs
  archs=$(lipo -archs "$1")
  for arch in arm64 x86_64; do
    if [[ " $archs " != *" $arch "* ]]; then
      echo "error: $1 missing $arch (found $archs)" >&2
      return 1
    fi
  done
}
verify_universal "$APP/Contents/Helpers/xray"
verify_universal "$APP/Contents/MacOS/Qarch"
verify_universal "$APP/Contents/Helpers/QarchCore"
"$APP/Contents/Helpers/QarchCore" --version
"$APP/Contents/MacOS/Qarch" --snapshot "$WORK/previews"
ditto -c -k --sequesterRsrc --keepParent "$APP" "$OUT/Qarch-macOS-universal-1.1.1-macos.7.zip"
ditto -c -k --keepParent "$WORK/previews" "$OUT/Qarch-macOS-preview-images.zip"
cp "$WORK/previews/macOS-dark-0.png" "$OUT/Qarch-macOS-preview.png"
(cd "$OUT" && shasum -a 256 *.zip *.tar.gz > SHA256SUMS-macOS.txt)
