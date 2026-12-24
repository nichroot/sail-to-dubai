#!/bin/bash
set -e

export HOME=/home/mersdk
export USER=mersdk
TARGET=motorola-dubai-aarch64
SRC=/parentroot/home/nichroot/sail-to-dubai/hybris/mw/ofono-binder-plugin-ext-qti
OUT=/parentroot/home/nichroot/sail-to-dubai/hybris/mw/qtibinderpluginext.so

echo "=== 1. Ensuring -devel packages are installed in $TARGET ==="
sb2 -t "$TARGET" -R zypper --non-interactive in -y \
  ofono-devel \
  libofonobinderpluginext-devel \
  libgbinder-radio-devel \
  libgbinder-devel \
  libglibutil-devel \
  glib2-devel \
  gcc make pkg-config

echo "=== 2. Building ofono-binder-plugin-ext-qti (main / 2f4b25f) ==="
sb2 -t "$TARGET" bash -c "
  set -e
  cd '$SRC'
  make clean || true
  make release
"

cp "$SRC/build/release/qtibinderpluginext.so" "$OUT"
chown 1000:1000 "$OUT"
ls -lh "$OUT"
sha256sum "$OUT"
echo "DONE!"
