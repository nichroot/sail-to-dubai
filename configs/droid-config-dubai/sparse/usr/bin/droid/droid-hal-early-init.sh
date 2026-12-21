#!/bin/sh
# Persistent early-init setup for Motorola Edge 30 (dubai) on hybris-21.0 (Android 14).
# Merges sparse-14 device init expectations with pure Android 14 /vendor, /apex,
# property_contexts, and linkerconfig without mixing Android 16 super partitions.

set +e

HYBRIS_SYS="/usr/libexec/droid-hybris/system"
HYBRIS_VND="/usr/libexec/droid-hybris/vendor"
HYBRIS_APEX="/usr/libexec/droid-hybris/apex/com.android.runtime"
HYBRIS_PROP="/usr/libexec/droid-hybris/property_contexts"

# 1. Ensure pure Android 14 /vendor is mounted if not already bound by vendor.mount
if [ -d "$HYBRIS_VND/bin" ]; then
    mkdir -p /vendor
    mountpoint -q /vendor || mount --bind "$HYBRIS_VND" /vendor
fi

# 2. Expose coherent Android 14 runtime under /system
bootstrap_linker="$HYBRIS_SYS/bin/bootstrap/linker64"
mkdir -p /system
if [ -x "$bootstrap_linker" ]; then
    source_inode=$(stat -L -c '%d:%i' "$bootstrap_linker" 2>/dev/null || true)
    target_inode=$(stat -L -c '%d:%i' /system/bin/bootstrap/linker64 2>/dev/null || true)
    if [ -n "$source_inode" ] && [ "$source_inode" != "$target_inode" ]; then
        mount --bind "$HYBRIS_SYS" /system
    fi
fi

# Vendor init scripts and ELF DT_RPATHs may refer to /system/vendor
if [ ! -e /system/vendor ] && [ ! -L /system/vendor ]; then
    ln -s /vendor /system/vendor
fi

# Expose Android 14 system_ext binaries & VINTF manifests (hwservicemanager, hidl_memory)
if [ -d "$HYBRIS_SYS/system_ext" ]; then
    if [ -d /system_ext ] && [ ! -L /system_ext ]; then
        mountpoint -q /system_ext || mount --bind "$HYBRIS_SYS/system_ext" /system_ext
    elif [ ! -e /system_ext ]; then
        ln -sfn /system/system_ext /system_ext
    fi
fi

# 3. Ensure com.android.runtime APEX is available under /apex and /bootstrap-apex
if [ -d "$HYBRIS_APEX" ]; then
    mkdir -p /apex/com.android.runtime /bootstrap-apex/com.android.runtime
    mountpoint -q /apex/com.android.runtime || mount --bind "$HYBRIS_APEX" /apex/com.android.runtime
    mountpoint -q /bootstrap-apex/com.android.runtime || mount --bind "$HYBRIS_APEX" /bootstrap-apex/com.android.runtime
fi

# 4. Ensure *_property_contexts exist at /
if [ -d "$HYBRIS_PROP" ]; then
    for f in plat_property_contexts vendor_property_contexts product_property_contexts system_ext_property_contexts odm_property_contexts; do
        if [ -f "$HYBRIS_PROP/$f" ] && [ ! -e "/$f" ]; then
            ln -sfn "$HYBRIS_PROP/$f" "/$f"
        fi
    done
fi

# 5. Bind-mount vendor Adreno EGL libraries onto /system/lib{64,}/egl (matching sparse-14)
for libdir in lib64 lib; do
    vendor_egl="/vendor/${libdir}/egl"
    sys_egl="/system/${libdir}/egl"
    if [ -d "$vendor_egl" ]; then
        mkdir -p "$sys_egl"
        source_inode=$(stat -L -c '%d:%i' "$vendor_egl" 2>/dev/null || true)
        target_inode=$(stat -L -c '%d:%i' "$sys_egl" 2>/dev/null || true)
        if [ -n "$source_inode" ] && [ "$source_inode" != "$target_inode" ]; then
            mount --bind "$vendor_egl" "$sys_egl"
        fi
    fi
done

# 6. Create /data/vendor runtime directories expected by vendor HALs/daemons
mkdir -p \
    /data/vendor/bluetooth \
    /data/vendor/ramdump/bluetooth \
    /data/vendor/wifi/sockets \
    /data/vendor/wifi/hostapd/ctrl \
    /data/vendor/wifi/wpa_supplicant \
    /data/vendor/wifi/wpa/sockets \
    /data/vendor/camera \
    /data/vendor/connectivity \
    /data/vendor/audio/acdbdata/delta \
    /data/vendor/radio \
    /data/vendor/modem_config

chown bluetooth:bluetooth /data/vendor/bluetooth /data/vendor/ramdump/bluetooth 2>/dev/null || true
chmod 0770 /data/vendor/bluetooth /data/vendor/ramdump/bluetooth 2>/dev/null || true

chown wifi:wifi \
    /data/vendor/wifi \
    /data/vendor/wifi/sockets \
    /data/vendor/wifi/hostapd \
    /data/vendor/wifi/hostapd/ctrl \
    /data/vendor/wifi/wpa_supplicant \
    /data/vendor/wifi/wpa \
    /data/vendor/wifi/wpa/sockets 2>/dev/null || true
chmod 0770 \
    /data/vendor/wifi \
    /data/vendor/wifi/sockets \
    /data/vendor/wifi/hostapd \
    /data/vendor/wifi/hostapd/ctrl \
    /data/vendor/wifi/wpa_supplicant \
    /data/vendor/wifi/wpa \
    /data/vendor/wifi/wpa/sockets 2>/dev/null || true

chown camera:camera /data/vendor/camera 2>/dev/null || true
chmod 0770 /data/vendor/camera 2>/dev/null || true
chown radio:radio /data/vendor/connectivity 2>/dev/null || true
chmod 0771 /data/vendor/connectivity 2>/dev/null || true
chown audio:audio /data/vendor/audio 2>/dev/null || true
chmod 0770 /data/vendor/audio 2>/dev/null || true
chown media:audio /data/vendor/audio/acdbdata /data/vendor/audio/acdbdata/delta 2>/dev/null || true
chmod 0770 /data/vendor/audio/acdbdata /data/vendor/audio/acdbdata/delta 2>/dev/null || true
chown system:radio /data/vendor/radio 2>/dev/null || true
chmod 0770 /data/vendor/radio 2>/dev/null || true
chown radio:root /data/vendor/modem_config 2>/dev/null || true
chmod 0570 /data/vendor/modem_config 2>/dev/null || true

# 7. Generate /linkerconfig/ld.config.txt cleanly using our Android 14 linkerconfig
if [ -x "$HYBRIS_SYS/bin/linkerconfig" ]; then
    mkdir -p /linkerconfig /linkerconfig/bootstrap
    LD_LIBRARY_PATH="$HYBRIS_SYS/lib64" "$HYBRIS_SYS/bin/linkerconfig" --target /linkerconfig >/dev/null 2>&1 || true
    if [ -f /linkerconfig/ld.config.txt ] && [ ! -e /linkerconfig/bootstrap/ld.config.txt ]; then
        cp -a /linkerconfig/ld.config.txt /linkerconfig/bootstrap/ld.config.txt 2>/dev/null || true
    fi
fi

# 8. Ensure Wi-Fi config, sku_yupik audio configs, and RIL init are in place
HYBRIS_VND="/usr/libexec/droid-hybris/vendor"
if [ -f "$HYBRIS_VND/etc/wifi/WCNSS_qcom_cfg.ini" ] && [ ! -e "$HYBRIS_VND/firmware/wlan/qca_cld/qca6750/WCNSS_qcom_cfg.ini" ]; then
    mkdir -p "$HYBRIS_VND/firmware/wlan/qca_cld/qca6750"
    cp -a "$HYBRIS_VND/etc/wifi/WCNSS_qcom_cfg.ini" "$HYBRIS_VND/firmware/wlan/qca_cld/qca6750/WCNSS_qcom_cfg.ini" 2>/dev/null || true
fi
if [ -d "$HYBRIS_VND/etc/audio/sku_yupik" ]; then
    for f in "$HYBRIS_VND/etc/audio/sku_yupik/"*; do
        b=$(basename "$f")
        [ ! -e "$HYBRIS_VND/etc/$b" ] && ln -s "audio/sku_yupik/$b" "$HYBRIS_VND/etc/$b" 2>/dev/null || true
    done
fi
if [ -f "$HYBRIS_VND/etc/audio_policy_configuration.xml" ] && grep -q 'tagName="HDMI Out"' "$HYBRIS_VND/etc/audio_policy_configuration.xml"; then
    sed -i '/tagName="HDMI Out"/,/<\/devicePort>/d; /sink="HDMI Out"/,/\/>/d' "$HYBRIS_VND/etc/audio_policy_configuration.xml" 2>/dev/null || true
fi
if [ -f "$HYBRIS_VND/etc/init/qcrilNrd.rc" ]; then
    sed -i '/service vendor\.qcrild /,/^$/s/^[[:space:]]*disabled$//' "$HYBRIS_VND/etc/init/qcrilNrd.rc" 2>/dev/null || true
    sed -i '/service vendor\.qcrild2 /,/^$/s/^[[:space:]]*disabled$//' "$HYBRIS_VND/etc/init/qcrilNrd.rc" 2>/dev/null || true
fi
if [ -f "$HYBRIS_VND/build.prop" ] && ! grep -q "persist.radio.multisim.config=" "$HYBRIS_VND/build.prop"; then
    echo "persist.radio.multisim.config=dsds" >> "$HYBRIS_VND/build.prop" 2>/dev/null || true
fi
if [ -f "$HYBRIS_VND/lib64/hw/com.qti.chi.override.so" ] && [ ! -e "$HYBRIS_VND/lib64/com.qti.chi.override.so" ]; then
    ln -s "hw/com.qti.chi.override.so" "$HYBRIS_VND/lib64/com.qti.chi.override.so" 2>/dev/null || true
fi
if [ -f "$HYBRIS_VND/etc/media_codecs_yupik_v1.xml" ] && [ ! -e "$HYBRIS_VND/etc/media_codecs.xml" ]; then
    ln -s "media_codecs_yupik_v1.xml" "$HYBRIS_VND/etc/media_codecs.xml" 2>/dev/null || true
fi
if [ -f "$HYBRIS_VND/etc/media_codecs_performance_yupik_v1.xml" ] && [ ! -e "$HYBRIS_VND/etc/media_codecs_performance.xml" ]; then
    ln -s "media_codecs_performance_yupik_v1.xml" "$HYBRIS_VND/etc/media_codecs_performance.xml" 2>/dev/null || true
fi
if [ -f "$HYBRIS_VND/etc/init/android.hardware.camera.provider@2.4-service_64.rc" ] && ! grep -q "cam_egl" "$HYBRIS_VND/etc/init/android.hardware.camera.provider@2.4-service_64.rc"; then
    echo "    setenv LD_LIBRARY_PATH /usr/libexec/droid-hybris/system/lib64/cam_egl:/usr/libexec/droid-hybris/system/lib64:/vendor/lib64/egl:/vendor/lib64:/system/lib64" >> "$HYBRIS_VND/etc/init/android.hardware.camera.provider@2.4-service_64.rc" 2>/dev/null || true
fi
if [ -f "$HYBRIS_VND/etc/init/vendor.qti.media.c2@1.0-service.rc" ] && ! grep -q "LD_LIBRARY_PATH" "$HYBRIS_VND/etc/init/vendor.qti.media.c2@1.0-service.rc"; then
    echo "    setenv LD_LIBRARY_PATH /usr/libexec/droid-hybris/system/lib:/vendor/lib:/system/lib" >> "$HYBRIS_VND/etc/init/vendor.qti.media.c2@1.0-service.rc" 2>/dev/null || true
fi
if [ -f "$HYBRIS_VND/etc/vintf/manifest.xml" ] && grep -q "android.hardware.media.omx" "$HYBRIS_VND/etc/vintf/manifest.xml"; then
    sed -i '/<hal format="hidl">/{:a;N;/<\/hal>/!ba;/android\.hardware\.media\.omx/d}' "$HYBRIS_VND/etc/vintf/manifest.xml" 2>/dev/null || true
fi
if [ -d "$HYBRIS_VND/etc/vintf/manifest" ] && [ ! -f "$HYBRIS_VND/etc/vintf/manifest/vendor.dolby.media.c2@1.0-service.xml" ]; then
    cat > "$HYBRIS_VND/etc/vintf/manifest/vendor.dolby.media.c2@1.0-service.xml" << 'EOF_C2_XML'
<manifest version="1.0" type="device">
    <hal format="hidl" override="true">
        <name>android.hardware.media.c2</name>
        <transport>hwbinder</transport>
        <version>1.0</version>
        <interface>
            <name>IComponentStore</name>
            <instance>default</instance>
        </interface>
    </hal>
</manifest>
EOF_C2_XML
fi

if [ -d "$HYBRIS_VND" ] && [ ! -e "$HYBRIS_VND/rfs/msm/mpss/readwrite" ]; then
    mkdir -p "$HYBRIS_VND/rfs/msm/mpss/readonly" 2>/dev/null || true
    ln -sf /mnt/vendor/persist/rfs/msm/mpss "$HYBRIS_VND/rfs/msm/mpss/readwrite" 2>/dev/null || true
    ln -sf /mnt/vendor/persist/rfs/shared "$HYBRIS_VND/rfs/msm/mpss/shared" 2>/dev/null || true
    ln -sf /data/vendor/tombstones/rfs/modem "$HYBRIS_VND/rfs/msm/mpss/ramdumps" 2>/dev/null || true
    ln -sf /mnt/vendor/persist/rfs/msm/mpss "$HYBRIS_VND/rfs/msm/mpss/hlos" 2>/dev/null || true
    ln -sf /vendor/firmware_mnt "$HYBRIS_VND/rfs/msm/mpss/readonly/firmware" 2>/dev/null || true
fi

exit 0
