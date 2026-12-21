#!/bin/bash
set -e

export HOME=/home/mersdk
export USER=mersdk
TARGET=motorola-dubai-aarch64
SAIL_DIR=/parentroot/home/nichroot/sail-to-dubai
STAGE=$SAIL_DIR/hybris/mw/gst_stage
OUT_TAR=$SAIL_DIR/hybris/mw/gstdroid_push.tar.gz

rm -rf "$STAGE"
mkdir -p "$STAGE"

echo "=== 1. Building droidmedia-devel + droidmedia-flashlight ==="
DM_DIR=$SAIL_DIR/android/external/droidmedia
DM_BUILD=$SAIL_DIR/hybris/mw/dm_meson_build
rm -rf "$DM_BUILD"
sb2 -t $TARGET bash -c "
  set -e
  cd '$DM_DIR'
  meson setup '$DM_BUILD' --prefix=/usr --libdir=/usr/lib64 --buildtype=release
  ninja -C '$DM_BUILD'
"
DESTDIR="$STAGE" sb2 -t $TARGET ninja -C "$DM_BUILD" install
sed -i 's/^Version: .*/Version: 0.20261102.0/' "$STAGE/usr/lib64/pkgconfig/droidmedia.pc"
cp -a "$STAGE/usr/"* "/srv/mer/targets/$TARGET/usr/"

echo "=== 2. Building gst-droid ==="
GST_DIR=$SAIL_DIR/hybris/mw/gst-droid
GST_BUILD=$SAIL_DIR/hybris/mw/gst_meson_build
rm -rf "$GST_BUILD"
sb2 -t $TARGET bash -c "
  set -e
  cd '$GST_DIR'
  meson setup '$GST_BUILD' --prefix=/usr --libdir=/usr/lib64 --buildtype=release
  ninja -C '$GST_BUILD'
"
DESTDIR="$STAGE" sb2 -t $TARGET ninja -C "$GST_BUILD" install

echo "=== 3. Packaging $OUT_TAR ==="
tar -czf "$OUT_TAR" -C "$STAGE" .
chown 1000:1000 "$OUT_TAR"
ls -lh "$OUT_TAR"
echo "DONE!"
