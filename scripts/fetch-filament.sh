#!/bin/sh
# Downloads the prebuilt Filament release for macOS into third_party/filament.
set -e
VERSION=${1:-v1.81.2}
cd "$(dirname "$0")/.."
mkdir -p third_party
curl -L -o third_party/filament-mac.tgz \
    "https://github.com/google/filament/releases/download/${VERSION}/filament-${VERSION}-mac.tgz"
rm -rf third_party/filament third_party/_filament
mkdir -p third_party/_filament
tar xzf third_party/filament-mac.tgz -C third_party/_filament
mv third_party/_filament/filament third_party/filament
rm -rf third_party/_filament third_party/filament-mac.tgz
echo "Filament ${VERSION} ready in third_party/filament"
