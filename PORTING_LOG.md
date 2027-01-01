# Porting Log — Struggles, Root Causes & Fixes

Detailed chronological notes for Sailfish OS `5.1.0.11` (`aarch64`) on Motorola Edge 30 (`dubai` / `sm7325`).

---

## 1. Early Boot, Dynamic Partitions & Android ABI Mismatch
- **Problem:** `linkerconfig` failed because dynamic partitions (`dynpart-system_a`, `dynpart-product_a`, `dynpart-system_ext_a`) weren't mounted; mixing stock `libfs_mgr.so` (`fmt::v11`) with port-built `libbase.so` (`fmt::v10`) crashed `droid-hal-init`.
- **Context:** See `meta/ANTIGRAVITY_HANDOFF.md` for full details from the early boot session.
- **Persistent pieces:** `droid-mount-dynparts.sh` and `droid-hal-early-init.sh` in `configs/droid-config-dubai/sparse/usr/bin/droid/`.

## 2. Haptics / Vibrator Permissions
- **Problem:** Vibration worked manually as root, but wasn't integrated into Sailfish UI (`ngfd`).
- **Fix:** Added `droid-vibrator-perms.service` (`After=droid-hal-init.service`) to `chmod 0666 /sys/class/leds/vibrator/{activate,duration,state}` on boot. Confirmed `-rw-rw-rw-` after reboot.

## 3. Touchscreen (`goodix_brl_mmi` / `gt9916S`) Dead After Reboot
- **Context:** Touch was temporarily disabled in `/var/lib/environment/compositor/droid-hal-device.conf` (removed `-plugin evdevtouch`) due to physical screen damage / ghost touches.
- **Problem:** After restoring `-plugin evdevtouch` and rebooting, touch still didn't respond.
- **Root Cause:**
  - `cat /sys/class/touchscreen/primary/drv_irq` was `0`.
  - `cat /sys/class/touchscreen/primary/ic_ver` showed `Product ID: gt9916S`, `Build ID: 0000`, `Config ID: 00000000`.
  - `firmware_class.path` was `/vendor/firmware_mnt/image`, which has no Goodix firmware — the actual files (`csot_goodix_cfg_group.bin`, `goodix-csot-gt9916S-2202250f-62187be9-dubai.bin`) live in `/vendor/firmware/`.
- **Fix:** Reloaded `goodix_brl_mmi` with `firmware_class.path=/vendor/firmware` -> `ic_ver` reported `Build ID: 62187be9`, `Config ID: 2202250f`, `drv_irq: 1`, and touch worked immediately.
- **Persistent Fix:** Added `configs/droid-config-dubai/sparse/etc/systemd/system/droid-touch-fw.service` (enabled on phone & in `multi-user.target.wants`). Runs `After=local-fs.target systemd-modules-load.service` and `Before=user@100000.service`, reloads `goodix_brl_mmi` with `/vendor/firmware` if `Build ID: 0000`, then restores `/vendor/firmware_mnt/image`.

## 4. Camera / Torch (`droidmedia` + `gst-droid`)
- **Struggles:**
  - Soong (`mka`) was too heavy on the laptop; built `droidmedia-devel` + `droidmedia-flashlight` + `gst-droid` inside the Sailfish SDK chroot (`scripts/sdk-chroot-dubai` + `scripts/build_gstdroid.sh`) using `meson`/`ninja`.
  - Flaky downloads from `releases.jolla.com` (`Curl error 56`) caused multiple retries before `gcc-13.4.0` cached.
  - Video recording initially crashed camera, then hung on stop, then saved unplayable video before becoming playable in Gallery.
- **Remaining:** Noticeable lag/delay when opening the camera app and starting/stopping video recording.

## 5. Cellular: MPSS `OFFLINE` / `0x0034` (`DEVICE_NOT_READY`)
- **Problem:** Modem booted `OFFLINE (3)` with zero RF bands.
- **Root Cause:** Early-boot `logdw_tap` revealed `tftp_server` failed to open `/vendor/rfs/msm/mpss/...` because `/vendor/rfs` didn't exist on `/vendor`.
- **Fix:** Created `/vendor/rfs/msm/mpss/` symlinks (`readwrite -> /mnt/vendor/persist/rfs/msm/mpss`, `shared -> /mnt/vendor/persist/rfs/shared`, `ramdumps -> /data/vendor/tombstones/rfs/modem`, `hlos -> /mnt/vendor/persist/rfs/msm/mpss`, `readonly/firmware -> /vendor/firmware_mnt`) and mirrored them into `droid-hal-early-init.sh`. MPSS now boots `ONLINE (0x00)` with GSM/WCDMA/LTE bands enabled.

## 6. Cellular: `ofono` Only Showed `Features = ["sim"]` on `/ril_1`
- **Problem:** QMI showed MPSS registered on `JIO 4G` (`LTE`, `405-862`), yet `ofono` `/ril_1` stayed at `Features = ["sim"]`, `SimManager.Present = false`, and `/ril_0` was missing from `GetModems`.
- **Root Cause:** The Jio SIM was physically in **SIM 1 (`/ril_0`)**, which was disabled in Sailfish `org.nemomobile.ofono.ModemManager` (`EnabledModems: ["/ril_1"]`), and `DefaultDataSim` still pointed to an old Vi IMSI (`<VI_IMSI_REDACTED>`).
- **Fix:**
  - Enabled `["/ril_0", "/ril_1"]` via `ModemManager.SetEnabledModems`.
  - Set `DefaultDataSim` and `DefaultVoiceSim` to Jio's IMSI (`<JIO_IMSI_REDACTED>`).
  - `/ril_0` immediately exposed all `ofono` features (`rat`, `ussd`, `net`, `cbs`, `stk`, `gprs`, `sms`, `sim`) and showed `Status: "registered"`, `Technology: "lte"`, `Name: "Jio (JIO 4G)"`, 4G label and signal bars on screen.

## 7. Mobile Data on Jio (IPv6-Only + CLAT / `tayga`)
- **Struggles:**
  1. `context1` (`jionet`) defaulted to `Protocol: "dual"`; Jio assigns IPv6-only (`2409:40f3:...`), so `ofono` logged `GPRS context: No IP address` and `connman` logged `DUAL no IPv4 address set`.
  2. Switching `/ril_0/context1` `Protocol` to `"ipv6"` allowed `ping6 2405:200:800::11` (`44.394 ms`), and `jolla.com` loaded, while IPv4-only sites failed.
  3. `connman` logs revealed CLAT (`/usr/sbin/tayga`) was failing:
     - `Failed to create file "/run/connman/tayga.conf.XXXXXX": No such file or directory`
     - `CLAT task failed to run, error -19/No such device`
     - `/dev/net/tun` was `crw-rw---- system vpn`.
  4. Also observed intermittent `netmgrd` `event=16` -> `event=2` clearing `rmnet_data*` addresses and `connman` `Set IPv6 host route error (Network is down)` loops during rapid retries (`status 4097`).
- **Fix:** Created `configs/droid-config-dubai/sparse/etc/systemd/system/connman.service.d/51-dubai-clat.conf`:
  ```ini
  [Service]
  RuntimeDirectory=connman
  ExecStartPre=-/bin/chmod 0666 /dev/net/tun
  ```
- **Verified:** `curl -sI http://neverssl.com` (IPv4-only) returned `HTTP/1.1 200 OK` over Jio 4G, and user confirmed mobile data works on the phone.

## 8. Open Roadblock: Jio Voice Calls & SMS (VoLTE / IMS)
- **Symptoms:**
  - Incoming calls say "switched off".
  - Outgoing calls fail ("problem with network").
  - SMS not receiving (cannot test sending yet due to no onscreen keyboard).
  - `IpMultimediaSystem` on `/ril_0` reports `Registered: false`, `VoiceCapable: false`, `SmsCapable: false`.
  - `IpMultimediaSystem.Register` returns `Error org.ofono.Error.Failed: Operation failed` (`qti_ims_result_request_complete: 2`).
  - `MessageManager.SetProperty("Bearer", "ps-preferred")` returns `NotImplemented`.
- **Root-Cause Evidence Collected (via `logdw_tap` + direct QMI probes):**
  - `qcrilNrd` logs:
    - `qcril_qmi_pdc_get_selected_config_ind_hdlr: no selected config id, QMI error code 16`
    - `hw_mbn_loaded = 0`, `sw_mbn_loaded = 0`
    - `/data/vendor/radio/iccid_0` contains `null,null,null`
    - `ro.boot.carrier = teleu`, `persist.vendor.radio.sw_mbn_update = 0` (stock `/vendor/build.prop`)
    - `/vendor/fsg/rjio_ind.mbn` (73.0K ELF MCFG MBN) IS present on the device.
  - QMI probes:
    - `IMSA` (`0x22`) `0x0020`: `QMI_ERR_NONE`, empty (not registered).
    - `IMSS` (`0x1d`) `0x003f`: `0x0039` (`NOT_PROVISIONED`).
    - `PDC` (`0x24`) `LIST_CONFIGS` (`0x0021`): `0x0039` (`NOT_PROVISIONED`, 0 configs).
    - Custom `pdc_load` `LOAD_CONFIG` (`0x0020`) returned `0x003a` at `off=0`.
  - `imsdaemon` logs (captured via `logdw_tap`):
    - `QmiImsaClient :qmi_client_init error. ErrCode : -2`
    - `RcsConfigManager : Received DCM SERVICE_ENABLE_STATUS event with mask value 0`
  - **Resolved in modem (2026-12-24 12:35 IST):**
    - Earlier `pdc_load` probe used wrong message IDs (`0x0020` is `RESET`, `0x0021` is `INDICATION_REGISTER`).
    - Exact `libqmi` `qmi-service-pdc.json` IDs (`PDC` service `0x24`): `0x22` Get Selected, `0x23` Set Selected, `0x24` List Configs, `0x26` Load Config, `0x27` Activate Config (and indication result is `TLV 0x01`, `uint16`).
    - Built custom static/dynamic aarch64 `pdc_tool` (using Sailfish SDK sysroot + `clang-r498229b`, `AF_QIPCRTR`, `QRTR_TYPE_NEW_LOOKUP=10`).
    - Confirmed `LIST(type=1)` had `25` SW configs with **none selected** (`SELECTED(type=1)` empty) and no `RJIO_IND` (`dd2c0c121e818b4623fdb790f0df6a767468e4b8`).
    - Ran `load /vendor/fsg/rjio_ind.mbn dd2c0c121e818b4623fdb790f0df6a767468e4b8` (`74,736 / 74,736` bytes -> `LOAD COMPLETE!`), `select` (`err=0x0000`), and `activate` (`err=0x0000`).
    - **Verified on Infinity X 4.2 (slot `_b`) immediately after reboot:**
      - `gsm.network.type: NR_SA,Unknown` (**Jio True5G Band n78 unlocked!**)
      - `mOperatorAlphaLong: Jio True5G`
      - `getRilVoiceRadioTechnology: 20(NR_SA)`, `getRilDataRadioTechnology: 20(NR_SA)`
      - `availableServices: [VOICE,SMS,VIDEO]`, `mDataConnectionState: 2`.

## 9. Sleep Battery Drain (`goodix_gesture_wakelock` Loop) & Touch Resume Firmware Fix
- **Symptoms:** Severe battery drain with screen off; `/sys/power/suspend_stats` stayed at `success: 0`, `fail: 0` (MCE `get_suspend_stats` showed `0` ms suspended).
- **Diagnostics:**
  - Healthy / ruled out: `lpm_levels.sleep_disabled=1` is in `/proc/cmdline` but runtime `/sys/module/lpm_levels/parameters/sleep_disabled` is already `N`; CPU governors are `schedutil` at min freq; `cpuidle` `C0`/`C1`/`C2` enabled; RPMh `master_stats` shows `APSS`, `MPSS`, `WPSS`, `ADSP`, `ADSP_ISLAND`, and `CDSP` all entering sleep; `panel0-backlight` goes to `bri=0/3514 bl_power=4`.
  - Noted: `/sys/power/mem_sleep` defaults to `[s2idle] deep` (not yet switched to `deep` persistently pending unplugged test).
  - **Root Cause:** `goodix_brl_mmi` (`goodix_ts_gesture_fod.c`) enables all gesture wakeups by default on probe (`goodix_gesture_enable(1)`, `/sys/devices/platform/goodix_ts.0/gesture/enable = 1`, `fod_en`/`double_en`/`single_en = enable`) even though Sailfish reports `double_tap_enabled=0` and `udfps_enabled=0`.
    - With the screen off, `dmesg` flooded every ~0.7 s with `[GTP-ERR][brl_send_cmd:416] failed get valid cmd ack`, `[GTP-ERR][brl_gesture:274] failed send gesture cmd`, and `[GTP-ERR][gsx_gesture_ist:393] failed get gesture data` (`725+` errors in one session).
    - `goodix_gesture_wakelock` (`/sys/class/wakeup/wakeup37`) stayed continuously held (`690,763 ms` / ~11.5 min straight), completely blocking sleep.
- **Fix Applied & Persisted:**
  - Writing `0` to `/sys/devices/platform/goodix_ts.0/gesture/enable` immediately stopped `GTP-ERR` spam (froze at `725`) and released `goodix_gesture_wakelock` (`active_time_ms` dropped from `690763` -> `0`).
  - Added and enabled `configs/droid-config-dubai/sparse/etc/systemd/system/droid-goodix-gesture-off.service` (`After=droid-touch-fw.service`, `Before=user@100000.service`).
  - **Driver Gotcha:** Do **not** write to `fod_en`/`double_en`/`single_en` after `enable=0` — `gsx_fod_type_store` returns `0` bytes when unregistered, causing `sh` (`echo`) to spin in an infinite retry loop burning CPU. Only write `0` to `gesture/enable` when not already `0`.
- **Touchscreen Resume Side-Effect & Fix:**
  - With `gesture/enable=0`, screen blanking now properly powers off the touch IC (`goodix_ts_power_off`).
  - On wake, `goodix_brl_mmi` tries to reload firmware using `firmware_class.path` (which `droid-touch-fw.service` had restored to `/vendor/firmware_mnt/image`), leaving `ic_ver` at `Build ID: 0000`, `Config ID: 00000000`, `drv_irq: 0` (dead touch).
  - **Fix:** Symlinked the 4 Goodix `.bin` firmware files from `/vendor/firmware/` into `/lib/firmware/` (`csot_goodix_cfg_group.bin`, `goodix-csot-gt9916S-2202250f-62187be9-dubai.bin`, `tianma_goodix_cfg_group.bin`, `goodix-tianma-gt9916S-2202250f-62187c3e-dubai.bin`) so the kernel always finds them even with `firmware_class.path=/vendor/firmware_mnt/image`.
  - Reloaded `goodix_brl_mmi` -> `Build ID: 62187be9`, `Config ID: 2202250f`, `drv_irq: 1`, `poweron: 1`, `gesture/enable: 0`.
- **12-Minute Unplugged Sleep Test Results (2026-12-24 07:05–07:17 IST):**
  - Battery: **`25%` (`3.798 V`) -> `25%` (`3.794 V`)** — **0% drop (4 mV)** over ~12 minutes unplugged.
  - `goodix_gesture_wakelock`: **0 new activations** (`active_count` stayed frozen at `2`, `total_time_ms` frozen at `696,739 ms`).
  - `GTP-ERR` breakdown: the `8,404` `gsx_fod_type_store` entries were leftover from the earlier one-time spin-loop PID before killing it; **0 new `brl_gesture` / `gsx_gesture_ist` errors**.
  - Touchscreen after wake: **Healthy** (`Build ID: 62187be9`, `Config ID: 2202250f`, `drv_irq: 1`, `poweron: 1`, `gesture/enable: 0`).
  - **Remaining follow-up for full suspend:**
    - `/sys/power/soc_sleep/stats` proves the SoC **is** entering hardware sleep while unplugged (`aosd: 250 s / 9011`, `cxsd: 261 s / 6284`, `ddr: 265 s / 6294`, `Client Votes: 0x0`) and stops sleeping the moment USB is plugged in (counts stayed frozen while plugged in).
    - `/sys/power/suspend_stats/success` is still `0` (`fail: 0`, MCE `get_suspend_stats` = `0 ms`), and `/sys/power/mem_sleep` is still `[s2idle] deep`.
    - Notably, this kernel exposes **no `/sys/power/autosleep`** (only `state`, `mem_sleep`, `wake_lock`, `wake_unlock`, `wakeup_count`), and `mce`'s `autosuspend_policy` is already `1`. `mce_mux` appears in `/sys/power/wake_lock` intermittently. Optional future test: check whether Sailfish/hybris `mce` supports `mem` suspend without `autosleep` (and test `mem_sleep=deep` safely).

## 10. Live Rootfs Backup & Slot `_b` Dualboot Feasibility Check
- **Live Backup Completed:** Streamed `/data/.stowaways/sailfishos` (~2.3 GB live, runtime mounts excluded) via `tar | gzip -1 | base64` over telnet to `backups/sailfishos-dubai-backup-2026-12-24.tar.gz` (**907.7 MB**).
  - Verified with `gzip -t` (exit `0`), zero leftover bytes, zero `tar` errors.
  - SHA-256: `34c4d02b709226563ff2b5c04002391ba1c43d7c12bc5f0e03fb2e53aba4f01a`.
  - Existing partition backups also present in `backups/`: `boot_a.img`, `vendor_boot_a.img`, `dtbo_a.img`, `vbmeta_a.img`, `vbmeta_system_a.img`, `modemst1.img`, `modemst2.img`, `persist.img`.
- **Slot `_b` Dualboot Check:**
  - Physical A/B partitions exist (`boot_b`, `vendor_boot_b`, `dtbo_b`, `vbmeta_b`, `vbmeta_system_b`, `modem_b`, `dsp_b`, `bluetooth_b`). `boot_b` and `vendor_boot_b` headers appear empty/blank.
  - `super` (`/dev/sde26`) is `8,512 MB` total. Slot `_a` + leftover `*-cow` snapshots (`product_a-cow` ~1919 MB, `system_a-cow` ~863 MB) consume `~7,114 MB`, leaving only `~1.4 GB` free (`~4.18 GB` even after removing COW snapshots).
  - `userdata` (`/dev/sde27`) is shared across slots and holds Sailfish in `/data/.stowaways/sailfishos`.
  - **PixelOS 17 XDA Check (`dsashwin`, thread `4780418`):** Confirmed clean flash requires **Format Data** and encryption is enabled by default (wiping Sailfish on shared `userdata`). Also confirmed **Google Wallet contactless payments do not work**, with no confirmation for Indian UPI/banking apps.
  - **Constraint:** Bootloader must remain **unlocked** (relocking breaks Sailfish AVB verification).
- **USB Charging Note:** Laptop USB (`SDP` / `USB_C`) supplies `5.04 V` with `curr=0` (phone still discharges slowly); use a wall charger for charging.

## 11. Dualboot Experiment (`sde27` Split / `sde28`) & Motorola ABL GPT Finding
- **Discovery (Major Win):** Sailfish on `dubai` does **not** use `super` (`/dev/sde26`) at all (`droid-mount-dynparts.sh` exits `0`; Android 14 `system`/`vendor` are bind-mounted from `/usr/libexec/droid-hybris/`). `hybris-boot.img` ramdisk selects the data partition on a single line (`DATA_PARTITION=/dev/sde27`).
- **Project Infinity X 4.2 (Android 17) Verified:** Downloaded to `/home/nichroot/edge30/` (`Project_Infinity-X-4.2-dubai-10.11.2026-GAPPS-OFFICIAL.zip`, MD5 exact match `3c64ee6e4b02f3324003efd360bc5a91`, `post-build=motorola/dubai_g/dubai:14/U1RDS34.80-40-5-6/ba4fd-68ef4`). Includes built-in PIF / TrickyStore / keybox spoofing.
- **Prepared Artifacts (on laptop):**
  - `backups/sailfishos-data-extra-2026-12-24.tar.gz` (49.1 KB, `/data` outside `.stowaways`, `gzip -t` OK).
  - `backups/gpt/sde_primary_1mb.bin` & `sde_backup_1mb.bin` (original GPT backups).
  - `images/hybris-boot-sde28.img` (patched `DATA_PARTITION=/dev/sde28`, round-trip verified).
  - `images/hybris-boot-rescue.img` (RAM-only debug shell, `ALWAYSDEBUG=1`, `DATA_PARTITION=/dev/none`).
  - `images/sailfish-sde28.simg` (2.1 GB sparse ext4 image built via `mkfs.ext4 -d combined.tar`, `e2fsck -fn` clean — **doubles as a 25-second full Sailfish restore image via `fastboot flash userdata`!**).
- **Hard Blocker Found (Motorola ABL GPT Check — 100% Proven):**
  - Original `/dev/sde` GPT header has **`num_pe = 27`** (exact room for 27 partitions).
  - Test 1 (`num_pe = 32`, added `sde28` `sailfish`, 57.52 GiB): succeeded inside Linux, **rejected by ABL** (`slot-count: 1`, `Invalid partition name` for all partitions).
  - Test 2 (**`num_pe = 27` exact**, only shrank `sde27` `last_lba` to `170.00 GiB` leaving a `57.52 GiB` unpartitioned tail, all CRC32s valid): succeeded inside Linux, **still rejected by ABL** (`slot-count: 1`, empty `partition-size` for all partitions).
  - **Conclusion:** Motorola `dubai`'s `ABL` (`MBM-3.0`) strictly rejects **any** modification to `/dev/sde`'s GPT table (not just `num_pe > 27`).
- **Clean Recovery (100% Restored):**
  - Extracted **only** `gpt.bin` (`211,712` bytes, MD5 exact match `bc10ae52e292286468a18d4bfac05c10`) + `flashfile.xml` from `TELEU` `XT2203-1_DUBAI_RETGB_14_U1RDS34.80-40-5-6` on `mirrors-obs-1.lolinet.com` using HTTP Range requests (no 4 GB download).
  - Flashed `fastboot flash partition backups/gpt/stock_teleu/gpt.bin` (`0.303s`) -> `slot-count: 2` and all partitions (`boot_a`, `userdata`, etc.) restored immediately.
  - Rebooted cleanly back into untouched Sailfish OS on `192.168.2.15:2323`.
- **Takeaway for Dualboot on `dubai`:** Custom `sde` GPT edits of any kind are blocked by Motorola's ABL.

## 12. Breakthrough: True Zero-GPT-Edit Dualboot (`f2fs` FBE + Loop Image)
- **Key Insight:**
  - Sailfish's kernel already has `CONFIG_F2FS_FS=y`, `CONFIG_EXT4_FS=y`, `CONFIG_BLK_DEV_LOOP=y`, and `CONFIG_FS_ENCRYPTION=y`.
  - Infinity X 4.2 uses two separate encryption layers on `/dev/sde27`: `fileencryption=...` (FBE) and `metadata_encryption=aes-256-xts:wrappedkey_v0` (dm-default-key).
  - Removing **only** `metadata_encryption=...` (and `keydirectory=...`) in `vendor_boot_b` (`first_stage_ramdisk/fstab.qcom`, exact offset `24` for `vendor_ramdisk_size`) and `vendor_b` (`/etc/fstab.qcom`, exact 34-byte `security.selinux` preserved, `e2fsck -fn` clean) keeps **full Android 17 FBE `fileencryption` ON** while leaving the underlying `f2fs` filesystem mountable in plain Linux!
- **Slot Layout (100% stock `gpt.bin`, `num_pe = 27`):**
  - **Slot `_b`:** Project Infinity X 4.2 (Android 17) — owns `super` (`super_b.simg`, `5.1 GB` built via `lpmake`: `system_b`, `system_ext_b`, `product_b`, patched `vendor_b`), `boot_b`, patched `vendor_boot_b`, `dtbo_b`, `vbmeta_b`, `vbmeta_system_b`, `modem_b`, `dsp_b`, `bluetooth_b`, `fsg_b`.
  - **Slot `_a`:** Sailfish OS `5.1.0.11` — `boot_a` (`hybris-boot-loop.img`) mounts `/dev/sde27` (`f2fs`) -> loop-mounts `/ud/.sailfish/sailfishos.img` (`4.0 GB` ext4, SHA-256 `a8ca343db14498f47f6a775a4956c3ad995a2fe96a582c04d07c846b03816ac9`).
  - **Untouched:** `gpt.bin`, `abl`, `xbl`, `tz`, `persist`, `modemst1`, `modemst2`, `fsc`, and Sailfish's `_a` vendor/modem/dsp/bt/fsg partitions.
- **FULLY VERIFIED WORKING DUALBOOT (2026-12-24 10:58 IST):**
  - **Slot `_a` (Sailfish OS `5.1.0.11`):** Clean reboot auto-booted straight out of `/ud/.sailfish/sailfishos.img` (`/dev/loop0`). Re-applied `/lib/firmware/` Goodix symlinks and `droid-goodix-gesture-off.service` (`enabled / active`, `drv_irq=1`, `gesture=0`, touch confirmed working by user). Expanded online (`fallocate -l 24G` + `losetup -c /dev/loop0` + `resize2fs /dev/loop0`) -> **`23.5G` total, `2.1G` used, `21.4G` free** (`9%`).
  - **Slot `_b` (Project Infinity X 4.2 / Android 17):** Booted cleanly through **Welcome screen -> full setup -> Home Screen** on `super_b.simg` + patched `vendor_boot_b`/`vendor_b` (`metadata_encryption` removed, **full FBE `fileencryption` ON**)! After activating `RJIO_IND` via QMI `PDC`, Infinity X 4.2 immediately connected to **`Jio True5G` (`NR_SA`, Band n78, `VOICE,SMS,VIDEO`)** with working calls & SMS.
  - **Root on Slot `_b`:** Patched `boot_b` with `Magisk v31.1` (note: `ZygiskNext v1.5.3` caused a 32-bit `zygote` `mmap` OOM bootloop on Android 17 — removed via `overlay.d/00-disable-zn.rc`, replaced with Magisk's built-in `zygisk=1` + `PlayIntegrityFork v19` + `TrickyStore v1.4.1`, `teeBroken=true`, `security_patch.txt = all=2026-12-05`).
  - **Next Optional Improvements:**
    1. Test live Jio voice calls & SMS on Sailfish OS (`slot _a`).
    2. Fix onscreen keyboard, camera lag/stutter, and eventually Bluetooth & NFC on Sailfish.

## 14. Jio True5G NR + VoLTE Calls + SMS FULLY WORKING on Sailfish OS (2026-12-24 20:14 IST)
- **Step 1 — MBN Activation:** Loaded/selected/activated `/vendor/fsg/rjio_ind.mbn` via custom QMI `PDC` `pdc_tool`. Sailfish `/ril_0` immediately registered on **`Jio (Jio True5G)` (`Technology: "nr"`)** with `IpMultimediaSystem`: `Registered: true`, `VoiceCapable: true`, `SmsCapable: true`.
- **Step 2 — Root cause of dropped calls & missing SMS:**
  - `dubai` runs `vendor.qti.hardware.radio.ims@1.7` (HIDL) with Motorola's **+2 transaction code shift** (same quirk as Moto G52 `rhode`):
    - `callStateChanged_1_2` was arriving on code **`26`** (instead of `24`), so the older `ofono-binder-plugin-ext-qti` (`71b9d41`, `2026-11-12`) logged `imsradio0 > 26 ???` + `failed to parse incoming SMS data`!
    - `onIncomingImsSms` was arriving on code **`28`** (instead of `26`), logging `imsradio0 > 28 ???` and dropping SMS!
    - `onRingbackTone` (code `3`) logged `failed to parse ringback tone data`.
- **Step 3 — Fix:**
  - Cross-compiled latest `ubports/ofono-binder-plugin-ext-qti` (`main` commit `2f4b25f`, includes `2622c68` config overrides + `64dacba` call/DTMF/conf fixes) directly using `clang-r498229b` + Jolla's `-devel` RPMs (`118 KB`, SHA-256 `55e6453df94e35905bb1df44296a963f359a986c3d20866eba4330356c9c2d1d`). No `sudo` or `sb2` needed.
  - Backed up original plugin to `/usr/lib64/ofono/plugins/qtibinderpluginext.so.orig`.
  - Installed Motorola `+2` `[qti]` overrides to `/etc/ofono/binder.d/qti.conf` (saved at `configs/droid-config-dubai/sparse/etc/ofono/binder.d/qti.conf`).
  - Restarted `ofono`: all 13 overrides applied cleanly, `QtiRadioRegInfo state:0 radiotech:15`, `ims_state=3`.
- **Verified by user:** **Outgoing calls, incoming calls, and SMS all work on Jio True5G NR!**
- **Remaining — `jionet` mobile data drop (exact smoking gun captured 2026-12-24 20:27 IST):**
  - `setupDataCall` succeeds with a valid Jio IPv6 address, DNS, and gateway, then `qcrilNrd` immediately sends an empty `dataCallListChanged` (`type=-1, ifname=, address=`) followed by `status=65535` (`active=0`), triggering an infinite retry loop:
    ```text
    binder_data_call_new_1_5() [status=0,cid=0,active=2,type=1,ifname=rmnet_data1,mtu=0,address=2409:40f3:...,dns=2405:200:800::11,gateways=fe80::...]
    binder_data_call_list_1_5() num=1 -> [status=0,cid=0,active=2,type=-1,ifname=,mtu=0,address=,dns=,gateways=,pcscf=]
    GPRS context: No IP address
    binder_data_call_list_1_5() num=1 -> [status=65535,retry=-1,cid=0,active=0,type=-1,ifname=,mtu=0,address=,dns=,gateways=,pcscf=]
    ```
  - **Ruled out:** `connman` (still drops with `connman` stopped), `useDataProfiles=true/false`, `allowDataReq=on/off`, `defaultDataProfileId=0`, `mmsDataProfileId=0` (tested in `/etc/ofono/binder.d/dubai.conf`, not just `ril_subscription.conf`), `radioInterface=1.4` vs `1.5`, and `nr` vs `lte` (happens identically on both).
  - **Confirmed data path itself works:** `curl -sI https://jolla.com` returned **`HTTP/2 200`** (and `ping6 2405:200:800::11` hit `37.646 ms`) during the window before `qcrilNrd` tears down `cid=0` (`try 1` OK, `try 2–5` dropped).
  - **Logging breakthrough (`scripts/logdw_listen.c`):** Android `logd` is absent from the hybris container (`/dev/socket/log*` does not exist), so we built a tiny `SOCK_DGRAM` listener at `/dev/socket/logdw` (`9.7 KB` aarch64 binary) that captures live `qcrilNrd` + `imsd` logs directly!
  - **Exact `qcrilNrd` teardown sequence captured via `logdw_listen` (2026-12-24 20:45 IST):**
    ```text
    mot_netmgr_client_event_cb: link=2 event=1   (UP)
    SetupDataCallRadioResponse_1_5: cid=0{0,-1,2,IPV6,rmnet_data2,2409:40f3:.../64,dns=2405:200:800::11,gw=fe80::...,mtu=1400,0,1400}
    mot_netmgr_client_event_cb: link=2 event=16  (RECONFIGURED: mtu 1400 -> 1372/1280)
    mot_netmgr_client_event_cb: link=2 event=2   (DOWN!)
    RadioDataCallListChangeInd_1_5: cid=0{0,-1,2,IPV6,rmnet_data2,2409:40f3:.../64,...,mtu=1372,0,1280}
    CallStateMachine.cpp: setCurrentState = DisconnectedState
    RadioDataCallListChangeInd_1_5: cid=0{65535,-1,0,,,,{},,,,0,0,0}
    ```
  - **Ruled out:** `connman`, `useDataProfiles=true/false`, `allowDataReq=on/off`, `defaultDataProfileId=0`, `mmsDataProfileId=0`, `radioInterface=1.4` vs `1.5`, `nr` vs `lte`, `accept_ra=0`, and patching `ofono-binder-plugin` `1.1.25` to send `dp->profileId = RADIO_DATA_PROFILE_DEFAULT (0)` (still triggered `event=16` → `event=2`; original `binderplugin.so` restored).
  - **Confirmed `tayga`/CLAT works:** Saw `tayga --config /run/connman/tayga.conf` start and bring up `clat` (`192.0.0.1/29`) while `jionet` stayed up briefly.
  - **Key contrast:** IMS (`rmnet_data5`/`rmnet_data6`, managed by `imsd` / `ImsDsiNetCtrlClient`) stays UP cleanly without flapping; only `jionet` (`cid=0`, started by `ofono-binder-plugin`) triggers `event=16` (`mtu 1400 -> 1372/1280`) → `event=2` (`DOWN`) → `DisconnectedState`.
  - **Config restored:** `/etc/ofono/binder.d/dubai.conf` (`radioInterface=1.5`, `useNetworkScan=true`), original `binderplugin.so` restored, `ofono` `active`.
  - **Android 17 (Infinity X 4.2, slot `_b`) comparison (2026-12-24 21:11 IST):**
    - On Android, `jionet` (`cid=0`) negotiates `type=IPV4V6`, `rmnet_data2`, `addresses=[192.0.0.2/27, 2409:40f3:.../64]`, `dns=[192.0.0.1, 2405:200:800::11]`, `gateways=[192.0.0.1, fe80::...]`, `mtuV4=1372, mtuV6=1400` (`192.0.0.2/27` is RFC 7335 IPv4-over-IPv6).
    - Android also runs `dpmd` (`init.svc.dpmd=running`), `persist.vendor.data.mode=concurrent`, and `ro.vendor.use_data_netmgrd=true` — none of which are present/set on Sailfish (`dpmd` binary not in hybris image).
    - Testing `Protocol=dual` on Sailfish still returned `type=IPV6, mtu=1372,0,1280` and hit the same `event=16` → `event=2` (`DOWN`) teardown loop.
  - **Fixed `droid-touch-fw.service` boot race (2026-12-24 21:20 IST):** Old unit finished in 0 ms before `/vendor/firmware` and `/sys/class/touchscreen/primary/ic_ver` appeared (leaving touch at `Build ID: 0000` on reboot). Added `/usr/local/sbin/droid-touch-fw.sh` (waits up to 30s for both paths, reloads `goodix_brl_mmi`, and sets `gesture/enable=0`) + `After=droid-hal-init.service`. Mirrored to `configs/droid-config-dubai/sparse/`.
  - **Checked `rmnet` modules & props (2026-12-24 21:32 IST):** All 4 (`rmnet_ctl`, `rmnet_core`, `rmnet_offload`, `rmnet_shs`) are loaded. Tested `persist.vendor.data.mode=concurrent` across reboot + `ofono` restart — still hits `Clearing active context` (`event=16` → `event=2` `DOWN`). `dpmd` binary is not present in the hybris image.
  - **Cleaned up `droid-touch-fw.service`:** Removed `Before=user@100000.service` after reboot check (`ic_ver` still reloaded to `62187be9`, `gesture/enable=0`, IMS `Registered: true`, `VoiceCapable: true`, `SmsCapable: true`).
  - **Note on reboot:** `ofono` came up before `slot1` once (`Power request failed`, only `/ril_1` visible); `systemctl restart ofono` restored `/ril_0` + IMS immediately.
  - **PERMANENT FIX — Direct QMI `WDS` over QRTR (`scripts/wds_up.c`, 2026-12-24 21:42 IST):**
    - Probed QRTR directly (`scripts/wds_probe.c`): `WDS` (`0x01`, `node=0 port=100`), `WDA` (`0x1a`), `DPM` (`0x2f`), `DSD` (`0x2a`) are all live.
    - Built `wds_up` (`14 KB`, SHA-256 `0ee081bcd61bda45eeea04e12b730332364ffda8c1923ff5e659e241518c16dc`) to bind unused `rmnet_data4` (`mux_id=5`) directly via `QMI_WDS_BIND_MUX_PORT (0x00A2)` → `SET_IP_FAMILY (0x004D, IPv6)` → `START_NETWORK_INTERFACE (0x0020, jionet)` → `GET_CURRENT_SETTINGS (0x002D)`, completely bypassing `qcrilNrd` and `netmgrd`. Clean `SIGTERM` handler calls `STOP_NETWORK (0x0021)`.
    - Installed & enabled **`/etc/systemd/system/jio-wds-data.service`** + **`/usr/local/sbin/jio-wds-data.sh`** (binds `/run/jio-resolv.conf` to `/etc/resolv.conf`).
    - **Verified rock-solid (dual-stack IPv6 + IPv4 CLAT!):**
      - IPv6: `5/5` consecutive `curl -sI -6 https://jolla.com` → **`HTTP/2 200`**, `ping6 2405:200:800::11` → **`0% packet loss`, `42.8 ms` avg**, `MTU=1400`, zero `event=16`/`event=2` drops.
      - IPv4 (`tayga` CLAT, `64:ff9b::/96`, `ipv6-addr` `${PREFIX}:0:0:0:1`, `map 192.0.0.2 ${PREFIX}:0:0:0:192`, `ip_forward=1`, `ipv6.conf.all.forwarding=1`): `ping -c 2 1.1.1.1` → **`0% packet loss`, `53.7 ms` avg**, `curl -sI -4 https://1.1.1.1` → **`HTTP/2 301`**.

## 13. No-Laptop A/B Slot Switcher (2026-12-24 15:00 IST)
- **Design:** Directly toggles the standard A/B GPT attribute bits on `/dev/sdd` (`_a`) and `/dev/sdf` (`_b`) (`active` = bit 50, `prio` = bits 48..49 [`3` active / `2` inactive], `tries` = bits 51..53 [`6`], `succ` = bit 54 [`1`]) after verifying **both** primary and backup GPT headers, entry arrays, and CRC32 checksums.
- **Sailfish OS (`slot _a`) → Android (`slot _b`) — VERIFIED WORKING:**
  - `scripts/slot_switch.c` cross-compiled (`clang-r498229b` + Sailfish SDK sysroot, `12 KB`, SHA-256 `cda8097f2ec1e539f7ec4aef61b898afdd931495c8cd00fbb98943796585ab9d`) and installed setuid root (`chmod 4755`) at `/usr/local/bin/slot_switch`.
  - `/usr/local/bin/switch-to-android` runs `slot_switch b` (logs to `/tmp/switch-to-android.log`), then triggers a clean reboot via `com.nokia.dsme.request.req_reboot` (fallback: `org.freedesktop.login1.Manager.Reboot` -> `/usr/bin/systemctl reboot`).
  - `/usr/share/applications/switch-to-android.desktop` adds a **Boot Android** icon to the Sailfish app grid. Requires `[X-Sailjail]\nSandboxing=Disabled` (without it, Sailjail blocks unprofiled `.desktop` entries and strips setuid).
  - **Verified:** Tapping **Boot Android** rebooted directly from Sailfish (`_a`) into Infinity X 4.2 (`_b`) with zero laptop needed.
- **Android (`slot _b`) → Sailfish OS (`slot _a`) — VERIFIED WORKING:**
  - `scripts/slot_switch_static.c` compiled freestanding (`-nostdlib -static -ffreestanding`, raw aarch64 Linux syscalls, zero libc dependency, `7.2 KB`, SHA-256 `14cde5316c66c6b5bff390dd255b4bc811247867e728287dd961c9ca6d5eb22f`). Auto-detects `/dev/block/sdd`/`sdf` (Android) vs `/dev/sdd`/`sdf` (Sailfish).
  - Installed at `/data/adb/slot_switch` (`0755`); read-only `status` check verified (`boot_a: active=0 prio=2 tries=6 succ=1`, `boot_b: active=1 prio=3 tries=6 succ=1`).
  - Standalone script: `/data/adb/switch-to-sailfish.sh`.
  - Magisk module: `/data/adb/modules/boot_sailfish/` (**Boot Sailfish OS**) with `action.sh` so tapping **Action** in Magisk → Modules switches to `_a` and reboots cleanly into Sailfish OS.
  - **Verified:** Tapping **Action** on **Boot Sailfish OS** rebooted directly from Infinity X 4.2 (`_b`) back into Sailfish OS (`_a`) with zero laptop needed.

## 15. `lipstick2vnc` Screen Mirroring + Stable Browser/Data Fixes (2026-12-24 22:50 IST)
- **`lipstick2vnc` (Sailfish `scrcpy` equivalent) over USB (`192.168.2.15:5900`) — VERIFIED WORKING:**
  - Installed official Jolla `5.1.0.11` RPMs (`libvncserver`, `lipstick2vnc`).
  - **Blocker 1 — Silent exit `1` with touch unloaded:** Disassembly showed `lipstick2vnc` scans `/dev/input/event*` for `EVIOCGBIT(EV_ABS)` bits `ABS_MT_POSITION_X` (`0x35`) and `ABS_MT_POSITION_Y` (`0x36`). Because `goodix_brl_mmi` was unloaded to stop ghost touches, it cleared `m_initialized` and exited `1`. **Fix:** Cross-compiled a minimal virtual multitouch `/dev/uinput` daemon (`vtouch`, `1080x2400`, `/dev/input/event2`, `chmod 0666`).
  - **Blocker 2 — `RFB_CLIENT_REFUSE` on `usb0`:** `lipstick2vnc` hardcodes `QNetworkInterface::interfaceFromName("rndis0")`. **Fix:** Backed up `/usr/bin/lipstick2vnc` to `.orig`, patched length `6 -> 4` at offset `0x85ec` and `"rndis0"` -> `"usb0\0\0"` at offset `0xd3c0`.
  - **Blocker 3 — `Permission to bind lipstick_recorder_manager denied`:** Restored `setgid privileged` (`chmod 2755 /usr/bin/lipstick2vnc`).
  - Started as `defaultuser` with `WAYLAND_DISPLAY=../../display/wayland-0`, `QT_QPA_PLATFORM=wayland` -> full RFB 3.8 handshake (`01 01` `None`), verified working with `vncviewer 192.168.2.15:5900`.
- **Intermittent Mobile Data Drop — Fixed:**
  - `rmnet_data2` (IMS) and `rmnet_data4` (internet) both had IPv6 default routes at `metric 1024`, causing traffic/DNS to hit the IMS tunnel intermittently; SLAAC privacy extensions (`use_tempaddr=2`) also added a temporary address on `rmnet_data4`.
  - **Fix (live + persisted in `/usr/local/sbin/jio-wds-data.sh`):** `net.ipv6.conf.rmnet_data4.use_tempaddr=0`, `net.ipv6.conf.rmnet_data2.accept_ra_defrtr=0`, `ip -6 route replace default dev rmnet_data4 metric 50`, and `clat` MTU clamped to `1372`. Verified **5/5** HTTPS sites (`jolla.com` 200, `google.com` 301, `example.com` 200, `wikipedia.org` 301, `cloudflare.com` 301) and `1.1.1.1` (`0%` loss, `31 ms`).
- **Sailfish Browser "offline mode" — Fixed:**
  - Browser reported `"Browser is currently in offline mode and can't browse the Web."` because ConnMan reports `State = "idle"` when `wds_up` brings up `rmnet_data4` outside ConnMan.
  - `/usr/share/sailfish-browser/shared/ResourceController.qml:123` explicitly pushed `"offline": !connectionHelper.connected` to Gecko (bypassing `user.js`).
  - **Fix:** Backed up `ResourceController.qml` to `.orig`, changed line 117 to `readonly property bool connected: true`, and also wrote `user.js` (`network.manage-offline-status=false`, `network.offline-mirrors-connectivity=false`, `browser.offline=false`). Verified working by user.

## 17. Storage Expansion (`64G`), Boot Races, Camera ZSL & BT/NFC/GPS Audit (2026-12-25)
- **Sailfish Storage Expanded (`24G → 64G`):** Resized `/data/.sailfish/sailfishos.img` offline from Android (`slot _b`) with `fallocate -l 64G` → `e2fsck -fy` → `resize2fs` → `e2fsck -fn` (clean). Sailfish now sees **`62.9G` total, `60.6G` free (`3%`)**; shared `/data` (`sde27`) has `158G` free.
- **Android (`slot _b`) Idle Battery Drain Check:** `18h 41m` (`3.3%` uptime), `465 mAh` total discharge — **`250 mAh` (54%)** was cellular scanning out-of-service (`oos 95.4%`, no SIM), plus a one-time `19m 55s` `BootCompletedIndexingJobService` wakelock.
- **Post-Reboot Verification & Boot Races Fixed:**
  - `ofono.service` came up cleanly with both `/ril_0` and `/ril_1` (`50-dubai-wait-ril.conf` worked).
  - `dubai-vnc.service` hit `Address already in use` because Sailfish's static user unit `vnc.socket` grabbed port `5900` first. Fixed via `systemctl --user mask --now vnc.socket vnc.service` + `pkill lipstick2vnc` + `StartLimitIntervalSec=0`. Also tuned to `--scale 0.4` (`432×960`, no `--smooth`). Verified `RFB 003.008` → `01 01`.
  - `jio-wds-data.service` added `After=ofono.service`, `StartLimitIntervalSec=0`, and `RestartSec=15` so it doesn't hit start-limit before modem registration.
- **Camera Lag Fixed (`droid-camera-tweaks.service`):**
  - `logdw_listen` showed `camera.disable_zsl_mode=1` (forcing `slowJpegMode=1`), `AcquirePerfLock() failed`, and a one-time `camera.provider@2.4-service_64` `SIGABRT` when `dconf` started on camera `1`.
  - Reset default camera to rear `0`, persisted `setprop camera.disable_zsl_mode 0` via `droid-camera-tweaks.service` (`enabled` + `active`). Verified improved by user.
- **Bluetooth / NFC / GPS Audit:**
  - **Bluetooth:** `vendor.bluetooth-1-0-qti` is disabled in `disabled_services.rc` and `bluebinder.service` is masked. Missing 4 HIDL interface libs in minimal hybris-21.0 system image: `android.hardware.bluetooth@1.0.so`, `com.dsi.ant@1.0.so`, `vendor.qti.hardware.btconfigstore@1.0.so`, `vendor.qti.hardware.btconfigstore@2.0.so`. All vendor `*-impl.so` blobs are already present.
  - **NFC:** `dubai` has ST21NFC hardware (`ro.vendor.hw.nfc=st`, `st21nfc.ko`, `STFlashTool`, `nfcd` running), missing `android.hardware.nfc@1.2-service.st` + `android.hardware.nfc@1.2.so`.
  - **GPS:** All `android.hardware.gnss@1.0`–`2.1` libs and `geoclue-provider-hybris-binder` are already installed; `gnss_service` is currently disabled in `disabled_services.rc`.
  - Full Soong bootstrap on the 11 GB RAM laptop OOM'd at shard `1024/1025`; next step is extracting the 5–6 missing Android 14 files from stock firmware or building on `>16 GB` RAM+swap.

## 18. `wait_for_keymaster` Loop Fix, `nichroot` Branding & Live `set_hz` Tool (2026-12-26)
- **Battery Drain Audit on Sailfish:**
  - **`wait_for_keymaster` infinite 1 Hz loop (FIXED):** Spawned `binder-list` + logged `"Waiting for keymaster"` every second for 4h 15m (`15,000+` spawns + `binder: undelivered death notification` spam). Replaced with a bounded 30s timeout (`.orig` backup saved) and killed the runaway PID.
  - **Damaged touchscreen interrupt spam:** `goodix_brl_mmi` still emits `[GTP-INF][brl_event_handler:1490] Unsupported event status` ~60 times/min even with `gesture/enable=0`.
  - `libmotoactions.so` confirmed completely quiet (2 log lines since boot).
- **`nichroot` Branding:** Added native Sailfish snippet `/usr/share/jolla-settings/pages/about/detail-snippets/900-nichroot.qml` (`Ported by: nichroot · sail-to-dubai`), mirrored in `configs/droid-config-dubai/sparse/`.
- **Display Panel & Live Refresh Rate (`scripts/set_hz.c` → `/usr/local/bin/set_hz`, `10.5 KB`):**
  - Confirmed genuine OEM CSOT `nt37701` (`1080×2400` AMOLED, `48/60/90/120/144 Hz`) + Goodix `gt9916S` (`62187be9` / `2202250f`).
  - Built `set_hz` talking directly to `display.qservice` on `/dev/vndbinder` (`SET_ACTIVE_CONFIG=25`, `GET_ACTIVE_CONFIG=26`, `GET_CONFIG_COUNT=27`). Verified live switching `0` (`60 Hz`) → `1` (`144 Hz`) → `0` (`60 Hz`) with zero reboot/flicker.
  - **Optional TODO (if using a 120/144 Hz panel):** event-driven dynamic refresh-rate daemon (`48 Hz` off / `60 Hz` idle / `120–144 Hz` on touch) + Sailfish OS update checklist (re-apply `lipstick2vnc` & `ResourceController.qml` patches after OTA).

## 19. True Linux Suspend (`dubai-autosuspend.service`) — 3.2× Drain Reduction (2026-12-27)
- **Root Cause of `~1.6%/hr` Idle Drain:**
  - Unloading `goodix_brl_mmi` dropped load from `2.52` → `1.16` and stopped `2,072` SPI interrupts per 2 min, yet drain stayed at `1.66%/hr` (`69% → 57%` in `7h 13m`) because `rpmh_stats` showed **`APSS` slept only 2 times in 7+ hours** (`soc_sleep/stats` `aosd`/`cxsd`/`ddr` = `0`).
  - `/proc/config.gz` confirmed `# CONFIG_PM_AUTOSLEEP is not set` while `CONFIG_SUSPEND=y` and `CONFIG_PM_WAKELOCKS=y` are enabled.
- **1-Shot RTC-Timed Unplugged Test:** `echo mem > /sys/power/state` succeeded immediately (`suspend_stats/success: 0 → 1`, `aosd=8s`, `cxsd=9s`, `ddr=9s` out of 10s).
- **Bug Caught on First Overnight Run:** Reading `/sys/power/wakeup_count` blocked indefinitely whenever a wakeup event was active, so `dubai-autosuspend.sh` never suspended overnight (`57% → 40%` in `8h 25m`). Removed `wakeup_count` read (`echo mem > /sys/power/state` returns `EBUSY` safely).
- **VERIFIED 9h 41m Unplugged Result (`2026-12-27 06:40 → 16:21`):**
  - Battery: **`40%` → `35%`** (**`5%` in `9h 41m` = `0.52%/hr`**, down **3.2×** from `1.66%/hr`!).
  - `suspend_stats/success`: **`1 → 448`** (`447` clean cycles).
  - Deep hardware sleep: `aosd` = `26,416s`, `cxsd` = `27,149s`, **`ddr` = `27,191s` (~7.5h, 78%)**.
- **Further Tightened (2026-12-27 16:27):**
  - `dubai-autosuspend.sh`: keeps `10s` wait after screen-off, uses `2s` fast re-suspend when woken cleanly while screen stays `off` (targeting `~95%` deep sleep instead of `78%`).
  - `jio-wds-data.sh`: waits quietly (`sleep 120`) when `org.ofono.SimManager.Present == false` instead of restarting `wds_up` every `60s`.
  - Mirrored `usr/bin/droid/wait_for_keymaster` (30s bounded wait) into `configs/droid-config-dubai/sparse/`.
- **VERIFIED 21h 30m Unplugged Result w/ Fast-Resuspend + Bluetooth Enabled (`2026-12-27 17:27 → 2026-12-28 14:57`):**
  - Battery: **`61%` → `52%`** (**`9%` in `21h 30m` = `0.42%/hr`, `~10%/day`**, ~**4× better** than `1.66%/hr` baseline!).
  - `suspend_stats`: **`success=305`**, `fail=4` (`last_failed_dev: 17a10040.qcom,wcn6750`).
  - Deep hardware sleep (`22h 02m` uptime): `aosd` = `61,975s` (`17h 13m`), `cxsd` = `63,738s` (`17h 42m`), **`ddr` = `63,838s` (`17h 44m`, ~`80.5%` uptime / ~`82.5%` of unplugged window)**.
  - `goodix_brl_mmi` unloaded, no SIM inserted, `dubai-autosuspend`/`bluebinder`/`jio-wds-data`/`ofono`/`dubai-vnc` all active.
- **Wake Investigation & Wi-Fi Power Save Fix (2026-12-28):**
  - Log analysis across `309` sleep cycles: **`total_sleep=76,558s` vs `total_awake=863s` (`98.9%` suspended, avg `247.8s`, max `599s`, only `4` `rc!=0`)** — userspace loop is already near-optimal.
  - Top resume IRQs (`dmesg`): `IRQ 236 pm8xxx_rtc_alarm` (`147` — `dsme-server` 60s `iphb` ticks when active + `health@2.1-serv` 10-min checks), `IRQ 252 smp2p` (`25`), `pon_kpdpwr_status` (`2`), `WLAN_CE_2` (`1`).
  - Biggest easy win: `iw dev wlan0 get power_save` was **`off`** (`70 MB` RX on 2.4 GHz; `last_failed_dev: 17a10040.qcom,wcn6750`), explaining the `~12,720s` inside `s2idle` outside `ddr` sleep (`63,838s / 76,558s = 83.4%`). Enabled `power_save on` (`0%` ping loss) and persisted it before suspend entry in `dubai-autosuspend.sh`.
- **VERIFIED 24h 49m Radios-Off Result (`2026-12-29 00:25 → 2026-12-30 01:14`):**
  - Battery: **`80%` → `71%`** (**`9%` in `24h 49m` = `0.36%/hr`, `~8.7%/day`, `~14.6 mA` avg on `4,047 mAh`** — **4.6× better** than `1.66%/hr` baseline!), `4.082 V`, `30.0°C`.
  - `480` clean `s2idle` suspend/exit cycles in window (`1,046` success / `26` transient `alarmtimer.0.auto -16` retries since boot).
  - `soc_sleep/stats` (`33h 45m` total uptime): `aosd` = `89,561s`, `cxsd` = `92,071s`, **`ddr` = `92,224s` (`25h 37m`)** — virtually the entire idle window spent in hardware `ddr` deep sleep.
  - Top resume IRQs: `pm8xxx_rtc_alarm` (`164`), `smp2p` (`52`), `pon_kpdpwr_status` (`8`), `pon_resin_status` (`1`), `volume_up` (`1`), `0` Wi-Fi wakes (`bt_power`/`hci0`/`phy0` soft-blocked, `st21nfc` idle `0`, `goodix_brl_mmi` unloaded, no SIM).
- **Rock-Bottom Optimization Pass (2026-12-30):**
  - **Disabled `health-hal-2-1` (`android.hardware.health@2.1-service`):** Was the sole holder of `CLOCK_BOOTTIME_ALARM` (`clockid: 9`, firing every `60s`/`600s` -> `164` wakes/day + `319` UFS `sync()`/SCSI flushes because `CONFIG_SUSPEND_SKIP_SYNC` is unset on `5.4`). Confirmed `mce` reads battery directly from `/sys/class/power_supply/battery` via `battery-udev.so` (`get_battery_level`/`status`/`charger_state` unaffected) and `gnss@2.1-service` stays `running`. Stopped live & persisted in `disabled_services.rc` (backup in `/root/disabled_services.rc.bak-health`); `alarmtimer_fired` dropped `3 → 2`.
  - **Replaced `dubai-autosuspend.sh` with event-driven C daemon (`scripts/dubai-autosuspend.c`, `18.6 KB`, `376 KB` RAM):** Cross-compiled with `clang-r487747c` + Sailfish target sysroot (`libdbus-1.so.3` + `libc.so.6`). Zero polling/forks while awake or charging (`0.0%` CPU measured, down from `87s` CPU), `250ms` fast-resuspend (8× shorter than `2,000ms`), backs off on `EBUSY`, only spawns `iw` when `wlan0` operstate is `up`, checks both `/ril_0` and `/ril_1` for active calls. Mirrored `dubai-autosuspend.service` & synced `disabled_services.rc` into repo.
  - **Remaining measured levers:** (1) `connman OfflineMode=false` keeps both `/ril_0` and `/ril_1` `Online=true` with no SIM (`MPSS` woke `246,999` times / `3.7h` awake across `33.8h` uptime). (2) `/sys/power/mem_sleep` is `[s2idle] deep`; kernel `lpm-levels.c` implements real `lpm_suspend_enter()` (`psci_enter_sleep` + CPU hot-unplug) — awaiting confirmation for a one-shot test. (3) `lipstick2vnc` burns `~42.5%` CPU while a VNC client is connected even when `dpms=Off` (goes away once display is replaced and `dubai-vnc` is disabled).
  - **Disabled unused `/ril_1` + Verified `mem_sleep=deep` (2026-12-30 01:28 IST):**
    - Set oFono `ModemManager.SetEnabledModems(["/ril_0"])` (user only plans to use 1 SIM).
    - Tested one-shot `echo deep > /sys/power/mem_sleep`: **`2` clean `PM: suspend entry (deep)` cycles** (`suspend_stats success: 1046 → 1048`, `fail: 26` unchanged), `Disabling non-boot CPUs ...` → `Enabling non-boot CPUs ...` (all 8 CPUs `0-7`, `gnss`/`bt`/`nfc`/`wifi`/`usb0`/`ofono` healthy).
    - **Subtle wake race caught from logs:** On the first Power press (`01:28:15.791`, `IRQ 232 pon_kpdpwr_status`), `250ms` fast-resuspend beat `mce` flipping `display_status_ind` to `"on"`, so the daemon re-entered `deep` at `01:28:16.112` until the second press (`01:28:18.100`). **Fix:** raised `FAST_RESUSPEND_MS` `250 → 1500` ms, added `panel0-backlight/bl_power == 4` check (`panel_bl_off()`), and persisted `mem_sleep=deep` on daemon startup (`enable_deep_mem_sleep()`).
  - **VERIFIED 19h 20m Airplane Mode `deep` Result (`2026-12-30 02:07 → 21:27 IST`):**
    - Battery: **`65%` (`2,631 mAh`) → `59%` (`2,384 mAh`)** (**`6%` / `247 mAh` in `19h 20m` = `0.31%/hr`, `~7.4%/day`, `~12.8 mA` avg** — **5.4× better** than `1.66%/hr` baseline, `~13.5 days` standby!), `3.948 V`, `32.0°C`.
    - **`131` clean `PM: suspend entry (deep)` cycles**, `0` `s2idle`, `0` new fails (`suspend_stats: 1048 → 1179`, `fail: 26` unchanged). Sleep stretches reached **`30m 01s`** straight (`19:06:53 → 19:36:54 → 20:06:55 → 20:36:57 → 21:06:58`).
    - `pm8xxx_rtc_alarm` wakes dropped **`164 → 40` (`4×` fewer!)**; `MPSS` wakes dropped **~100×** (`1,341` in `20.2h` = `0.018/s` vs `~2/s` before Airplane Mode). `soc_sleep/stats` delta (`+73,024s`): `ddr +69,190s` (`19h 13m`), `cxsd +69,188s`, `aosd +67,429s` (nearly **100%** of the unplugged window in hardware `ddr` deep sleep). Top resume IRQs: `smp2p` (`72`), `pm8xxx_rtc_alarm` (`40`), `pon_kpdpwr_status` (`14`).

## 16. Persistent VNC + Cleanups + Moto Actions (`libmotoactions.so`) (2026-12-24 23:12 IST)
- **Persistent VNC (`dubai-vnc.service`):** Added `/usr/local/sbin/dubai-vnc.sh` + `/etc/systemd/system/dubai-vnc.service` (mirrored in `configs/droid-config-dubai/sparse/`). Starts `vtouch`, chmods its `/dev/input/event*` `0666`, adds idempotent `iptables` `usb0` TCP `5900`, waits for `lipstick`, runs `lipstick2vnc`. Confirmed `enabled` + `active (running)` (`664 KB`) + RFB 3.8 `01 01`.
- **Cleanups:** Mirrored `jio-wds-data.sh`, `jio-wds-data.service`, `50-jio.conf`, and `ofono.service.d/50-dubai-wait-ril.conf` (`After=droid-hal-init.service`) into `configs/droid-config-dubai/sparse/`; cleaned `/tmp/` on phone.
- **Moto Actions (`scripts/motoactions.c` -> `/usr/local/lib/libmotoactions.so`, `11 KB`):**
  - Queried `android.hardware.sensors@2.0::ISensors/default` via `libgbinder` (`55` sensors total). Confirmed Motorola ADSP virtual wakeup sensors (`0.000 mA`, `WAKE_UP | SPECIAL_REPORTING_MODE`):
    - **`ChopChop Wakeup`** (`handle=65638`, `type=65546`, `com.motorola.sensor.chopchop`)
    - **`Camera Gesture Wakeup`** (`handle=65578`, `type=65540`, `com.motorola.sensor.camera_activate`)
  - Loaded inside `sensorfwd` via `sensorfwd.service.d/50-motoactions.conf` (`LD_PRELOAD=/usr/local/lib/libmotoactions.so`, `CapabilityBoundingSet+=CAP_SETUID CAP_SETGID CAP_AUDIT_WRITE`, `ProtectHome=no`). Hooks `HybrisManager::processSample` and arms both handles via `HybrisManager::setActive(handle, true)` (zero conflict with `sensorfwd`, event-driven, zero polling).
  - **Drop privileges directly** (`fork()` + `setgid(100000)` + `setuid(100000)`) instead of `su` (avoids PAM `Permission denied` inside `sensorfwd`).
  - **Verified by user:** **Double-chop flashlight works!** **Double-twist camera works!** (Fixed camera launch by removing `-A` to match `jolla-camera.desktop`: `invoker --type=silica-qt5 -- /usr/bin/jolla-camera`.)
  - Confirmed **Flip to silence calls and alarms** is already built into Sailfish OS (**Settings → Gestures**).
- **Hotspot Tethering Slow / Broken — Fixed:**
  - `iptables -t nat POSTROUTING` was empty because `jio-wds-data.service` runs outside ConnMan, and there was no `TCPMSS` clamping for `clat` (`MTU 1372`) / `rmnet_data4` (`MTU 1400`).
  - Applied live & persisted in `jio-wds-data.sh`: `MASQUERADE` on `clat`, `TCPMSS --clamp-mss-to-pmtu` on `iptables` + `ip6tables` `FORWARD`, and explicit `FORWARD` rules between `tether` and `clat`. Verified working by user.

### Bluetooth Working & Reboot-Verified (2026-12-27)
- **Missing Android 14 HIDL libs:** `vendor.bluetooth-1-0-qti` failed to link `android.hardware.bluetooth@1.0.so` (and also needed `com.dsi.ant@1.0.so`, `vendor.qti.hardware.btconfigstore@1.0.so`, `vendor.qti.hardware.btconfigstore@2.0.so`).
  - Extracting from the Android 17 `vendor.img` hit `cannot locate symbol "_ZNSt3__122__libcpp_verbose_abortEPKcz"` against Sailfish's Android 14 `libc++.so`.
  - **Fix:** Built all 4 native Android 14 `android_vendor_arm64_armv8-a_shared` `.so` files directly from the existing `out/combined-lineage_dubai.ninja` (`prebuilts/build-tools/linux-x86/bin/ninja -j4` — only 26 steps, 21s, zero Soong regeneration!) and uploaded them to `/vendor/lib64/` with verified `sha256sum`.
- **Missing `/dev/vhci` (`# CONFIG_BT_HCIVHCI is not set`):** `bluebinder` connected to `IBluetoothHci/default` but failed to open `/dev/vhci`.
  - **Fix:** Compiled `drivers/bluetooth/hci_vhci.c` out-of-tree against `out/target/product/dubai/obj/KERNEL_OBJ` (`5.4.302-moto-g4e6e8fdd44cc-dirty`).
  - **Root-cause catch on first load (`dmesg-ramoops-0`):** Using `CROSS_COMPILE=aarch64-linux-android-` made clang emit `--target=aarch64-linux-android`, reading stack canaries from userspace `TPIDR_EL0` (`0x759c9246a0`) and oopsing in `vhci_read+0x2c`. Rebuilding with `CROSS_COMPILE=aarch64-linux-gnu-` matched the kernel's `--target=aarch64-linux-gnu` / `__stack_chk_guard` (`tpidr_el0` count: `0`).
  - Installed to `/lib/modules/5.4.302-moto-g4e6e8fdd44cc-dirty/extra/hci_vhci.ko`, ran `depmod -a`, and persisted via `/etc/modules-load.d/hci_vhci.conf`.
- **RFKill / GPIO 421 ordering:** Running `rfkill unblock bluetooth` before `vendor.bluetooth-1-0-qti` starts claims `bt-reset-gpio(421)` (`-16 EBUSY`). Keeping `bt_power` (`rfkill 0`) soft-blocked until the HAL claims it lets `IBluetoothHci` power up cleanly.
- **`disabled_services.rc.orig` gotcha:** `droid-hal-init` parses *every* file in `/system/etc/init/` regardless of extension, so commenting out `vendor.bluetooth-1-0-qti` in `disabled_services.rc` was silently overridden by `disabled_services.rc.orig` until the backup was moved to `/root/disabled_services.rc.orig`.
- **Result (verified across reboot):** `hci_vhci` auto-loads (`28672 1`), `init.svc.vendor.bluetooth-1-0-qti` = `running` (as `bluetooth`), `bluebinder.service` = `active (running)` (`bluebinder_wait.sh` + `bluebinder_post.sh` `0/SUCCESS`), `/org/bluez/hci0` registered with `/var/lib/bluetooth/board-address` populated. **User confirmed Bluetooth toggle ON and Sony headphones A2DP audio from SailTube work cleanly.**

### NFC Working Live (`ST21NFC`, 2026-12-28)
- **Kernel driver & configs already present:** `st21nfc.ko` was already in `/lib/modules/5.4.302-moto-g4e6e8fdd44cc-dirty/`, along with `/vendor/firmware/st21nfc_fw*.bin`, `/vendor/etc/libnfc-hal-st.conf`, `/vendor/etc/st21nfc_conf_*.txt`, `/vendor/bin/STFlashTool`, `android.hardware.nfc@1.2::INfc/default` in `manifest.xml`, and `nfcd-binder-plugin-1.2.0`.
- **Probed driver cleanly:** `modprobe st21nfc` succeeded immediately (`reset_gpio[374]`, `irq_gpio[377]`, `polarity_mode[1]`), creating `/dev/st21nfc` (`nfc:nfc 0660`). Persisted via `/etc/modules-load.d/st21nfc.conf`.
- **Built 5 native Android 14 vendor targets in 29s via `combined-lineage_dubai.ninja` (`[44/44]`):**
  - `android.hardware.nfc@1.0.so`, `android.hardware.nfc@1.1.so`, `android.hardware.nfc@1.2.so`
  - `nfc_nci.st21nfc.default.so`
  - `android.hardware.nfc@1.2-service.st` (+ installed `android.hardware.nfc@1.2-service.st.rc` to `/vendor/etc/init/`)
- **Result (reboot-verified):** `st21nfc` auto-loads (`36864 1`, `/dev/st21nfc` `nfc:nfc 0660`), `init.svc.vendor.st_nfc_hal_service` = `running` (as `nfc`), `nfcd` = `active` and binds `android.hardware.nfc@1.0::INfc/default (hidl) => "nfc0"`. Turning the screen ON powered the ST21NFC controller cleanly (`ST21NFC_SET_POLARITY_HIGH` + `Double Pulse Request`, `GetAll2`: `enabled=true`, `powered=true`, `supported_modes=15`, `mode=2`, `/vendor/firmware/st21nfc_fw.bin` & `/dev/st21nfc` open) and turning the screen OFF powered it right back down (zero idle drain). **User confirmed real NFC text tag detected & displayed.**
- **Custom Native `NFC Writer` App (2026-12-28):** `harbour-nfcinteractor 1.0.0` segfaulted (`sig=11`) inside `NfcInfo::nfcWriteTag()` on both URL and Text records, so we removed it and built `configs/droid-config-dubai/sparse/usr/share/dubai-nfc-writer/` (`qmlscene` + `pyotherside` + `libgio-2.0` persistent GDBus connection). Holds `Tag.Acquire(true)` on a single D-Bus connection across atomic `WriteData(0, tlv)` + byte-for-byte `ReadData` verification (fixing lock-drop races seen with per-call `gdbus` subprocesses). **User confirmed Text/URL writing & opening works!** Installed `jolla-settings-system-location-1.2.72.1` as well (missing from base image) so **Settings → System → Location** works.
- **Installed Chum `5.1_aarch64` apps:** `harbour-pure-maps-4.0.0` (`mapboxgl-qml`, `qmaplibregl`, `s2geometry`), `openrepos-logger-nfc-1.1.0`, `sailfishos-chum-gui-0.6.12`, plus `qt5-default`/`qtchooser`/`qt5-qtdeclarative-qmlscene` (`5.1.0.11`). Also added `webgl.disabled=false`, `webgl.force-enabled=true`, `webgl.enable-webgl2=true` to `sailfish-browser` `user.js`.

### Angelfish Browser (Qt6 + Chromium/WebEngine `6.8.3`) w/ Hardware WebGL (2026-12-28)
- **Why default browser failed on modern 3D Next.js site:** `sailfish-browser` `5.1.0.11` ships Gecko ESR 91 (`xulrunner-qt5-91.13.1`), which logged `SyntaxError: class static blocks are not currently supported` (ES2022).
- **Fix:** Resolved and installed `angelfish` + all 36 Qt6/KF6/`qt6-qtwebengine-6.8.3` deps (`116.8 MB` download / `421.6 MB` installed, `60.1G` free) from `home:/piggz:/qt6apps/sailfish_5.1_aarch64` + `home:/piggz:/qt6sb2/sailfish_51_aarch64`.
- **GPU / WebGL key finding:** This `qt6-qtwebengine` build ships without ANGLE/SwiftShader and defaults to `--disable-gpu-compositing`. `--use-gl=angle --use-angle=gles-egl` broke rendering, whereas **`--use-gl=egl --enable-webgl --ignore-gpu-blocklist --no-sandbox`** (persisted in `configs/droid-config-dubai/sparse/usr/local/bin/qt-runner`) binds directly to system `libhybris` `libEGL`/`libGLESv2`! **User confirmed the 3D interactive element now works.**
- **Breeze UI, missing toolbar icons & mobile scaling fix (2026-12-30):** Earlier Angelfish rendered with missing button icons and clunky layout because `kf6-kiconthemes` and `kf6-qqc2-breeze-style` were missing (leaving the `24.1 MB` embedded `libKF6BreezeIcons.so.6` unused), `qt-runner` forced `Material`, and `QT_SCALE_FACTOR=2.1` gave `514 dp` tablet width. Installed `kf6-qqc2-breeze-style-6.4.5` + `kf6-kiconthemes-6.18.0` (`+ kf6-karchive`, `kf6-kwidgetsaddons`) via `pkcon`, switched `qt-runner` to `org.kde.breeze` + `QT_QUICK_CONTROLS_MOBILE=1` + `KIRIGAMI_FORCE_STYLE=1` + `QT_SCALE_FACTOR=2.6` (`415 dp` mobile width), and added Breeze Dark colors / `Theme=breeze-dark` in `~/.config/kdeglobals`. Also added a 1-tap `Instagram` launcher (`dubai-instagram.desktop` + PNG icons `86`–`256` in `hicolor/*/apps/` — Sailfish Lipstick skips lone `.svg` files in `scalable/apps/`).
- **Standalone WebApp runtime & `breeze-icons` SVGs (2026-12-30):** `angelfish` itself doesn't link `libKF6IconThemes`/`libKF6BreezeIcons`, and `hicolor` lacks `index.theme`, so installed `breeze-icons-5.116.0` (real SVG icon files under `/usr/share/icons/breeze/` & `breeze-dark/`) + `/usr/share/icons/default/index.theme` (`Inherits=breeze-dark`) and added `QTWEBENGINE_DISABLE_SANDBOX=1` to `qt-runner`. Switched Instagram from single-instance `angelfish <url>` to KDE's dedicated **`/usr/bin/angelfish-webapp dubai-ig-link.desktop`** (`Type=Link`, `NoDisplay=true`, bare filename inside `~/.local/share/applications/`), giving it its own isolated WebEngine profile (`instagram-angelfish-webapp`) so it opens cleanly even while Angelfish is already running. Also added custom green Android PNG icons (`86`–`256`) for `switch-to-android.desktop` (`Boot Android`).

### GPS / GNSS Working & Reboot-Verified (`IGnss@2.1`, 2026-12-28)
- **Root cause of `SIGSEGV` at `0x8`:** `android.hardware.gnss@2.1-impl-qti.so` and `liblocation_api.so` dynamically `dlopen("libgnss.so")` for `getGnssInterface`, which was missing from `/vendor/lib64/` (leaving `mGnssInterface == nullptr`). All 8 GNSS config files (`gps.conf`, `izat.conf`, `flp.conf`, `lowi.conf`, `sap.conf`, `gnss_antenna_info.conf`, `apdr.conf`, `xtwifi.conf`) were also missing from `/vendor/etc/`.
- **Fix:** Built native Android 14 `libgnss.so` (`317K`, `[7/7]` in 33s) directly from `combined-lineage_dubai.ninja`, uploaded `libgnss.so` to `/vendor/lib64/` + all 8 `.conf` files from `device/motorola/sm7325-common/gps/etc/` to `/vendor/etc/` (`0644`, verified `sha256sum`), and commented out `gnss_service` in `disabled_services.rc`.
- **Result (reboot-verified):** `init.svc.gnss_service` = `running` (as `gps`), `geoclue-hybris` (`geoclue-provider-hybris-binder-0.3.0`) answers `GetProviderInfo` (`"Hybris"`, `"Android GPS provider"`) and initializes GNSS, AGNSS, AGNSS RIL, and GNSS Debug interfaces cleanly. User tentatively confirmed GPS works; outdoor satellite lock test and `XTRA_CA_PATH=/etc/ssl/certs` (if cold-start is slow) remain as optional follow-ups.

### Jolla `5.1.0.11` Repos, Default Apps & Storeman `0.7.4` (2026-12-28)
- **Why Chum warned `"will break my system"`:** Because `dubai` is an unregistered community port (`ssu s`: `not registered`), `ssu` lacked Jolla's base `5.1.0.11` repositories (`jolla`, `apps`, `hotfixes`), so Chum couldn't satisfy standard Sailfish library dependencies.
- **Repos added (`enabled=1` in `ssu`):**
  - `jolla-5.1.0.11`: `https://releases.jolla.com/releases/5.1.0.11/jolla/aarch64/`
  - `apps-5.1.0.11`: `https://releases.jolla.com/jolla-apps/5.1.0.11/aarch64/`
  - `hotfixes-5.1.0.11`: `https://releases.jolla.com/releases/5.1.0.11/hotfixes/aarch64/`
- **Missing default apps & settings installed (`62` RPMs, `22.6 MB` DL, `rpm -Uvh` OK):** `jolla-calculator`, `jolla-calendar`, `jolla-notes`, `jolla-mediaplayer`, `sailfish-filemanager`, `sailfish-office`, `sailfish-weather` (+ `openmeteo`, `metnorway`, `openweather` backends), `sailfish-audiorecorder`, `jolla-email`, `jolla-settings-system-orientation`, and `jolla-settings-system-sideloading`.
- **Storeman `0.7.4` (OpenRepos client):** Installed `harbour-storeman-0.7.4-release1_sfos4.2.aarch64.rpm` from `storeman-developers/harbour-storeman` (`RPM-build-results_SFOS5.0.0.43+.zip`) plus all `9` resolved `5.1.0.11` deps (`libsailfishsecrets`, `sailfishsecretsdaemon`, `sailfishsecretsdaemon-secretsplugins-default`, `libsailfishcrypto*`, `qt5-plugin-sqldriver-sqlcipher`, `sqlcipher`; `1.88 MB`). `sailfish-secretsd.service` auto-enabled in `user-session.target.wants`. Rootfs remains `2.7G` used / `60.1G` free (`4%`).
- **Verification & follow-up fixes (2026-12-28 22:20 IST):**
  - **Chum verified fixed:** Ran `pkcon -y refresh` over Wi-Fi (`RC=0`, cached all 9 repos in `/home/.zypp-cache/raw/`). Verified `pkcon -y install --only-download harbour-tooterb` resolves and downloads `3` dependencies from `jolla-5.1.0.11` (`amber-web-authorization`, `libamberwebauthorization`, `ssu-vendor-data-jolla`) + `harbour-tooterb` cleanly.
  - **Why `supertuxkart-data` still failed:** Upstream packaging bug in Chum OBS — `supertuxkart-data-1.5` requires `supertuxkart-bin = 1.5` and `supertuxkart-data-fonts = 1.5`, neither of which is published in Chum `5.1_aarch64`, `5.0_aarch64`, or `4.6_aarch64` (only `noarch` `-data`, `-music`, `-tracks` exist).
  - **Files app (`sailfish-filemanager`) blank home screen fixed:** Because Sailfish on `dubai` runs on a single loop-mounted rootfs (`/dev/loop0` at `/`) with no separate `/home` partition, `org.nemomobile.systemsettings`'s `PartitionModel` classifies `/dev/loop0` as `PartitionModel.Mass` (`4`), not `PartitionModel.User` (`2`), so `deviceStorageModel.count` was `0`. Changed `storageTypes: PartitionModel.User` → `PartitionModel.User | PartitionModel.Mass` in `/usr/share/sailfish-filemanager/qml/main.qml` (matching `Settings → System → Storage` in `storage.qml`; not mirrored verbatim because the file is proprietary-licensed). Verified `FINAL_COUNT=1` (`67,547,115,520` total / `64,488,992,768` free, `st=2`).
  - **Storeman `"network error"`:** Confirmed upstream OpenRepos outage — `harbour-storeman` logged `ServiceUnavailableError` on `https://openrepos.net/api/v1/apps?page=0` (`503 Service Temporarily Unavailable` from both phone and laptop).

## 20. Slot `_b` Switched from Magisk `31.1` → Built-in `KernelSU-Next legacy` (`Manual` Hooks) + `Zygisk Next 1.5.4` (2026-12-31)
- **Why built-in compile was required:** `dubai` `boot_b` (Project Infinity X 4.2, Android 17) runs non-GKI `5.4.302-moto-g981370321c19`, so no prebuilt KernelSU/KSU-Next/SukiSU LKMs exist (those require `android12-5.10+`).
- **Kernel build & ABI match:**
  - Fetched exact commit `981370321c19139153f662f9282da9ce80556c5e` from `LineageOS/android_kernel_motorola_sm7325` and integrated `KernelSU-Next` `legacy` (`aff55cb1`, `UAPI 7`, `KSU_VERSION_OVERRIDE=33355`, `KSU_VERSION_TAG_OVERRIDE=v3.4.2`, `preinit` enabled).
  - Built with live `/proc/config.gz`, `clang-r510928` (`18.0.0`), `LTO_CLANG=y`, `CFI_CLANG=y`, `SHADOW_CALL_STACK=y`, `MODVERSIONS=y`, `touch kernel/.scmversion` (exact `kernelrelease` with no `+`/`-dirty`), `HOSTCFLAGS_extract-cert.o="-DOPENSSL_IS_BORINGSSL"` (OpenSSL 4 host), `KCFLAGS="-Wno-error=fortify-source"`.
  - Cross-checked `Module.symvers` against `/vendor/lib/modules/utags.ko`: **`61/61` symbol CRCs matched (`0` mismatches)**, and runtime `lsmod` diff vs pre-switch backup was **empty** (`67` modules identical).
- **Root cause #1 — `CONFIG_KSU_SYSCALL_TABLE_HOOK` gap (`Unsupported | Not integrated`):**
  - On `KernelSU-Next legacy` (`aff55cb1`), `syscall_table_hook.c` only hooks `execve`/`execveat`/`faccessat`/`newfstatat`, and `supercall.c` only registers the `reboot` kprobe under `KSU_KPROBES_HOOK` — so `sys_reboot` (`KSU_INSTALL_MAGIC1`/`2`), `vfs_read`/`newfstat` (`init.rc` injection), and `input_event` (VolDown×3 safe mode) were never hooked.
  - **Fix:** Switched to **`CONFIG_KSU_MANUAL_HOOK=y`** with 6 minimal kernel hooks (`kernel/reboot.c`, `fs/exec.c`, `fs/open.c`, `fs/stat.c`, `fs/read_write.c`, `drivers/input/input.c`, moving `extern` declarations to file scope for `-Werror,-Wdeclaration-after-statement` and guarding `newfstat`/`fstat64` with `if (!error)` and `filename && !IS_ERR(filename)` in `__do_execve_file`). Also changed `core/init.c` to pass `NULL` instead of `struct user_arg_ptr *argv` to `ksu_handle_execveat_sucompat` to avoid a `sulog` `from_kernel` crash. Verified all 7 callsites in `vmlinux` disassembly (`llvm-objdump`; `ksu_handle_execveat` inlined into `__do_execve_file`).
- **Root cause #2 — Manager UAPI mismatch (`5` vs `7`):**
  - `KernelSU_Next_v3.4.2-spoofed` (`33355-5`) reported *"manager version 5 is too low... upgrade manager to version 7 or higher!"* against our `UAPI 7` kernel (`33355-7`).
  - **Fix:** Installed `KernelSU_Next_v3.5.0-spoofed` (`33808`, matching cert `0x3e6` / `79e59011...bf7`, `targetSdk=37`) and removed `v3.4.2-spoofed`. Recommended settings: disable `Check for updates`, enable `Restrict shell root to ADB`, keep `SELinux Enforcing`.
- **Clean Magisk removal & Sailfish preservation:**
  - Repacked clean stock Infinity X 4.2 ramdisk (**zero Magisk**), flashed `boot_b` only (`slot _a` and `userdata` untouched), removed `/data/adb/magisk*` and `com.topjohnwu.magisk`.
  - Preserved `/data/.sailfish/sailfishos.img` (`64G`), `/data/adb/slot_switch`, `/data/adb/switch-to-sailfish.sh`, `/data/adb/tricky_store/`, and `/data/adb/modules/{boot_sailfish,playintegrityfix,tricky_store}`.
- **`Zygisk Next 1.5.4` verified on Android 17:**
  - Installed `Zygisk-Next-1.5.4` (`905-8e766fa-release`) via `ksud 3.5.0 (uapi: 7)`. Unlike `1.5.3` under Magisk (which hit a 32-bit `zygote` OOM loop), reboot completed in **57s** with **`[✅zygote, ✅zygote_secondary, Root: ✅KernelSU (33355), ZL]`**, `zn-nsdaemon-zygote`, `zn-nsdaemon-zygote_secondary`, and `TrickyStore` all running cleanly alongside `boot_sailfish` and `playintegrityfix`.
- **Skipped SuSFS:** `kafuuchino-s/susfs4ksu` (`mix4-5.4-upstream-24.0`) targets BakaSU hooks rather than `KernelSU-Next legacy`, so left out to stay clean upstream.
- **Flashed clean unrooted stock `boot_b` (2026-12-31 23:44 IST):** Flashed unpatched Infinity X 4.2 `boot.img` (`SHA-256 6fb39409...67b7b`, zero `KernelSU:` strings, zero Magisk files in ramdisk) via `fastboot flash boot_b` and uninstalled `com.topjohnwu.magisk`. Verified `BOOT_COMPLETED=1`, zero `magisk`/`ksu`/`zn-`/`zygisk`/`tricky` processes, `NO_SU`, `NO_MAGISK`. `/data/.sailfish/sailfishos.img` (`64G`), `slot_switch`, `boot_sailfish`, and `slot _a` remain untouched. Planning to test APatch next (note: check/clear any inert `/data/adb/magisk*` left by the brief Magisk boot once rooted).

## 21. Slot `_b` Rooted with `APatch 11307` (`KernelPatch 0.14.0` / `0xe00`) (2027-01-01)
- **Zero kernel recompile:** Patched clean stock Infinity X 4.2 `boot.img` (`5.4.302-moto-g981370321c19`, `clang 22.0.2`) using `kptools-linux` (`0xe00`) + bundled `assets/kpimg` from `APatch_11307_6ccd02f_HEAD-release-signed.apk` (`CONFIG_KALLSYMS_ALL=y`, `is_gki: false`, `__cfi_slowpath`, `avc_denied`, `slow_avc_audit`, `input_handle_event`, `paging_init` all resolved cleanly). Repacked with stock ramdisk (`KERNEL_CMP_OK`, `RAMDISK_CMP_OK`, `96M`, SHA-256 `6bd15ac1...12cfa`).
- **Verified boot & cleanup:** Flashed `boot_b` only via `fastboot flash boot_b` (`1m 16s` clean boot, `lsmod` diff vs pre-switch backup **empty**). Installed `AndroidPatch` (`apd 11307`), verified root (`uid=0 context=u:r:shell:s0`), deleted inert leftover `/data/adb/magisk` and `/data/adb/magisk.db`.
- **Sailfish preserved:** `/data/.sailfish/sailfishos.img` (`64G`), `/data/adb/slot_switch`, `/data/adb/switch-to-sailfish.sh`, and `modules/{boot_sailfish,playintegrityfix,tricky_store}` intact (`slot _a` untouched).
- **Zygisk provider (`NeoZygisk v2.4` — verified 59s clean boot):**
  - `Zygisk Next 1.5.4` hit the Android 17 32-bit `zygote_secondary` (`app_process32`) `MarkCompact` `2 GB` `mmap` OOM crash (`Failed anonymous mmap(0x0, 2147479552): Out of memory`, `BOOT_COMPLETED=` empty) under APatch; recovered by disabling `zygisksu`.
  - Replaced with FOSS **`NeoZygisk v2.4`** (`289-08080ef-release`, `arm64`-only `ptrace` injection with Android 17 SDK 37 support). Booted cleanly in **59s** with `zygisk-ptrace64`, `zygiskd64`, `zygote64`, `zygote` (32-bit untouched), `TrickyStore`, `playintegrityfix`, and `boot_sailfish` all active.

## 22. Sailfish Network/Hotspot Deadlock, `iptables` Corruption & Stability Fixes (2027-01-01)
- **Root cause #1 — `connmand` D-Bus deadlock (hotspot not turning off / stalled network):**
  - Single-threaded `connmand` opened a connected UDPv6 DNS socket (`fd 26`) pinned to **`rmnet_data1` (IMS)** instead of `rmnet_data4`, because `jio-wds-data.sh` previously only set `accept_ra_defrtr=0` on `rmnet_data2` while IMS/ConnMan landed on `rmnet_data1`/`rmnet_data3` and leaked `metric 1024` default routes during boot. The TX queue hit **`143 KB`** (`0x23000`), blocking `connmand` in `sock_alloc_send_pskb` and freezing all ConnMan D-Bus replies.
  - **Fix:** Killed/restarted `connmand` (`do_sys_poll`, empty queue), set `accept_ra_defrtr=0` on all `rmnet_data*` interfaces, wiped stale `0.0.0.0 dev rmnet_data3` and `default dev rmnet_data{1,3}` / `proto ra` routes, and ensured `AutoConnect=false` on the ConnMan cellular service so it does not fight `jio-wds-data.service`.
- **Root cause #2 — ConnMan `clat` teardown & corrupted `nat.v4`/`mangle.v4` save files:**
  - Starting `connmand` brought down `clat` (not ignored). Worse, ConnMan `1.40` serialized `MASQUERADE` as `--to-ports :-0:0:7100::1c00:0` and `TCPMSS` as `SYNCOMMIT` (`print_iptables_rule() can't find library for target`), failing `connman_iptables_restore()` and wiping the `nat` and `mangle` tables on every restart.
  - **Fix:** Renamed the `tayga` tun device in `/usr/local/sbin/jio-wds-data.sh` to **`clat4`**, updated `/etc/systemd/system/connman.service.d/51-dubai-clat.conf` with `Environment="CONNMAN_ARGS=-I clat,clat4"`, `ExecStartPre=-/bin/rm -f .../iptables/nat.v4 .../iptables/mangle.v4`, and `ExecStartPost` re-ensuring `POSTROUTING -o clat4 -j MASQUERADE` and IPv4/IPv6 `TCPMSS` clamping. Replaced old `clat` `FORWARD` rules with `clat4`. Lowered `jio-wds-data.service` `RestartSec` from `60` to `15`.
- **Root cause #3 — DNS scoping & privacy IPv6 address:**
  - Moved `use_tempaddr=0` and `accept_ra_defrtr=0` **before** bringing `rmnet_data4` up (one clean IPv6 address instead of two).
  - Changed `/etc/systemd/resolved.conf.d/50-jio.conf` from global `DNS=` to `FallbackDNS=2405:200:800::11`, and wired `/usr/local/sbin/jio-wds-data.sh` to call `busctl org.freedesktop.resolve1.Manager SetLinkDNS` on `rmnet_data4` (with `RevertLink` on stop) so Wi-Fi DNS is never poisoned.
- **Verified:** `ping6` `0%` loss (`34 ms`), `curl` `example.com` `200` (`0.18s`), `1.1.1.1` (`-4`) `301` (`0.18s`), `jolla.com` (`-6`) `200` (`0.67s`). `clat4`, `nat`, `mangle`, and dual-stack survived `systemctl restart connman`. Hotspot ON/OFF toggled cleanly (`tether` `172.28.172.1/24` up, DNS proxy answered `example.com` with `rcode=0 answers=2`, instant teardown on OFF).
- **Other system fixes & findings:**
  - **`journald` flash wear:** Overrode `/etc/systemd/journald.conf.d/99-debug.conf` (`Storage=persistent` was writing ~300+ spam lines/min to flash) to `Storage=volatile`, `RuntimeMaxUse=8M`, `RateLimitIntervalSec=30s`, `RateLimitBurst=100` (verified `1.0M` / `8.0M` RAM journal).
  - **`policies-setup.service` failed unit:** Masked (since `usb-moded.service` is intentionally masked for USB RNDIS and `/usr/share/sailfish-policy/` does not exist) and cleared with `reset-failed` → **`0` failed units**.
  - **Stale `android.hardware.health@2.1` VINTF manifest:** Backed up and removed `/vendor/etc/vintf/manifest/android.hardware.health@2.1.xml` (left behind after `disabled_services.rc:89` disabled `health-hal-2-1`; polled at 1 Hz by `android.hardware.gnss@2.1-service-qti`). Takes effect on next boot.
  - **Known proprietary/kernel items left untouched:** `ISensorManager/default` polling (`qcrilNrd` via `/vendor/lib64/libsensorndkbridge.so`, `persist.vendor.radio.sar_sensor=0` already set), `goodix_brl_mmi` `GTP-INF` (`Unsupported event status`, no module params or sysfs log knob; left loaded to preserve physical touch), and `DW`-state Qualcomm kthreads (`soc:qcom,svm_ne`, `bm_ulog_kthread`) explaining baseline load average `~2.0` while CPU is ~90% idle.
- **Slot `_b` module note:** Following clean slate reset, `tricky_store`, `Yurikey`, and `TA_utl` were removed on Android 17; Slot `_b` now runs **`APatch 11307`** + **`NeoZygisk v2.4`** + **`PlayIntegrityFork v19`** + **`boot_sailfish`**.
