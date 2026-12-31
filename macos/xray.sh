#!/bin/bash
set -euo pipefail
work=$1
app=$2
version=v26.12.22
mkdir -p "$work"
for arch in arm64-v8a 64; do
  hash=feb840618e02b5df981a920f19b00222c5ff939dfde8e56ac2f7b2cf5a91e6da
  if [[ $arch == arm64-v8a ]]; then hash=c3557df4142391c5d10e9f05ef35bd7ed5ea0bb6e6d847eeb03ec350db2f130d; fi
  zip="$work/$arch.zip"
  if [[ ! -f $zip ]]; then
    curl -fsSL --retry 3 "https://github.com/XTLS/Xray-core/releases/download/$version/Xray-macos-$arch.zip" -o "$zip.part"
    mv "$zip.part" "$zip"
  fi
  echo "$hash  $zip" | shasum -a 256 -c -
  unzip -oq "$zip" xray LICENSE -d "$work/$arch"
done
bin="$app/Contents/Helpers/xray"
lipo -create "$work/64/xray" "$work/arm64-v8a/xray" -output "$bin"
chmod 755 "$bin"
codesign --force --sign - "$bin"
cp "$work/64/LICENSE" "$app/Contents/Resources/Licenses/Xray-MPL-2.0.txt"
echo "https://github.com/XTLS/Xray-core/tree/$version" > "$app/Contents/Resources/Licenses/Xray-source.txt"
"$bin" version
