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
- **Next Steps (after quota reset):**
  1. Fix QMI `PDC` `LOAD_CONFIG` request format (or trigger `mot_mbn` / `qcril_qmi_pdc`) to load & activate `/vendor/fsg/rjio_ind.mbn`.
  2. Investigate why `imsdaemon`'s `QmiImsaClient` gets `qmi_client_init` error `-2`.
  3. Confirm `IpMultimediaSystem` reaches `Registered: true`, `VoiceCapable: true`, `SmsCapable: true`, then test calls & SMS on Jio 4G.
  4. Re-check `connman` / `netmgrd` stability on `rmnet_data*` reconnects if needed.
  5. Fix onscreen keyboard, camera lag/stutter, and eventually Bluetooth & NFC.
