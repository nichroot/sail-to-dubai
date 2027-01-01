# Sailfish OS 5.1.0.11 (`Pispala`) Port — Motorola Edge 30 (`dubai`)

> **Public WIP Progress Repository** — openly tracks configs, helper scripts, milestones, struggles, root causes, and open roadblocks while porting Sailfish OS `5.1.0.11` (`aarch64`) to the Motorola Edge 30 (`dubai` / `dubai_g`, Snapdragon 778G+ `sm7325`).

If you're working on `dubai` or a similar Qualcomm `sm7325` / Android 14 hybris port, see [`PORTING_LOG.md`](PORTING_LOG.md) for every rabbit hole we hit and the exact root causes/fixes we found so far. Help or tips on **Jio VoLTE/IMS (`rjio_ind.mbn` via QMI `PDC` + `imsdaemon` `QmiImsaClient -2`)** are very welcome!

*Note: Currently developed on a damaged display (visible lines / occasional mouse testing) until a screen replacement.*

## Device & Base Info
- **Device:** Motorola Edge 30 (`dubai` / `dubai_g`, `sm7325`, A/B dynamic partitions, active slot `_a`)
- **Stock base:** Android 14 (`MBM-3.0-dubai_g-68ad1f84891-250428-U1RDS34.80-40-5-6-ba4fd`)
- **Hybris base:** LineageOS 21 / Android 14 (`mer-hybris/android` `hybris-21.0`)
- **Sailfish OS target:** `5.1.0.11` (`aarch64`)

## Quick Status
| Area | Status | Notes |
| --- | --- | --- |
| Boot / `systemd` / UI (`lipstick`) | Working (Dualboot!) | Slot `_a`: Sailfish auto-boots from `/data/.sailfish/sailfishos.img` (`/dev/loop0`, **`62.9G` / `59.7G` free**) inside Infinity X 4.2's FBE-encrypted `f2fs` `userdata` (zero GPT edits, stock `num_pe=27`). Slot `_b`: Project Infinity X 4.2 (Android 17, **APatch `11307` / `KernelPatch 0.14.0` (`0xe00`)** + **`NeoZygisk v2.4`** + **`PlayIntegrityFork v19`** on stock `5.4.302` kernel — zero Magisk / KSU remnants; `tricky_store`/`Yurikey` removed) |
| No-Laptop Slot Switcher | **Working (Both ways!)** | Sailfish → Android: 1-tap **Boot Android** icon (`slot_switch` setuid + `Sandboxing=Disabled`). Android → Sailfish: 1-tap **Action** on APatch module **Boot Sailfish OS** (`slot_switch_static`, `7.2 KB` syscall-only) |
| USB RNDIS / telnet debug | Working | `192.168.2.15:2323` |
| VNC Screen Mirror (`lipstick2vnc`) | **Working (Persistent)** | `192.168.2.15:5900` via `dubai-vnc.service` (`664 KB` idle). Uses virtual multitouch `vtouch` (`/dev/uinput`) so broken physical touch can stay unloaded, patched `rndis0`→`usb0`, `chmod 2755` (`privileged`) |
| Moto Actions | **Working (Both!)** | `libmotoactions.so` (`11 KB`, `LD_PRELOAD` in `sensorfwd`) uses ADSP wakeup sensors (`0.000 mA`): **double-chop flashlight** & **double-twist camera** both verified working. Flip-to-silence is built into Sailfish **Settings → Gestures** |
| Touchscreen (`goodix_ts` / `gt9916S`) | Working (currently unloaded) | `droid-touch-fw.service` + Goodix `.bin` symlinked into `/lib/firmware/` so wake-from-poweroff reloads firmware cleanly (temporarily `rmmod`'d to avoid ghost touches while using VNC) |
| Sleep / Deep Idle | **Working (`0.31%/hr`!)** | Event-driven C `dubai-autosuspend` (`19 KB`, `0%` CPU, **`mem_sleep=deep`** PSCI suspend w/ CPU hot-unplug, `1.5s` fast-resuspend + `bl_power` guard) + `health-hal-2-1` disabled + `/ril_1` disabled + `goodix` fix. **19h 20m Airplane Mode (`deep`): `65% → 59%` (`6%`, `0.31%/hr`, `~7.4%/day`, `~12.8 mA` avg, `131` clean `deep` cycles, `0` fails, `30-min` uninterrupted sleep stretches, `~99%` in `ddr` sleep — *5.4× better* than `1.66%/hr`!)** |
| Live Rootfs Backup | Verified | `sailfishos-dubai-backup-2026-12-24.tar.gz` (907.7 MB, `gzip -t` OK) + stock partition backups in `backups/` |
| Web Browsers (3D / WebGL) | **Working (`Angelfish` Qt6WebEngine `6.8.3`!)** | Default `sailfish-browser` (Gecko ESR 91) works for normal sites (`ResourceController.qml` + `user.js` offline fix) but hits ES2022 `SyntaxError: class static blocks`. Installed **Angelfish** + `angelfish-webapp` + `kf6-qqc2-breeze-style` + `kf6-kiconthemes` + `breeze-icons` + `/usr/local/bin/qt-runner` (`org.kde.breeze`, `QT_QUICK_CONTROLS_MOBILE=1`, `QT_SCALE_FACTOR=2.6`, `QTWEBENGINE_DISABLE_SANDBOX=1`, `--use-gl=egl --enable-webgl`). Isolated **Instagram** WebApp + **Boot Android** PNG icons installed |
| Default Apps & App Stores | **Installed (`5.1.0.11` + Chum + Storeman)** | Enabled `jolla-5.1.0.11`, `apps-5.1.0.11`, and `hotfixes-5.1.0.11` in `ssu` (`pkcon refresh` cached all 9 repos; **Chum dep resolution verified** via `harbour-tooterb`). Installed 12 missing default Sailfish apps/settings (`62` RPMs); fixed blank **Files** app (`PartitionModel.User \| PartitionModel.Mass` for `/dev/loop0`). Installed **Storeman `0.7.4`** (SFOS 5.0+ GitHub build + 9 `sailfishsecrets`/`sqlcipher` deps) alongside **Chum GUI `0.6.12`** |
| Haptics (`vibrator`) | Working | Fixed permissions via `droid-vibrator-perms.service` |
| Camera / Flash / Video | Working (Improved) | Photos, flash, and video work; reset default camera to `0` (stopped `SIGABRT` restart) and persisted `camera.disable_zsl_mode=0` via `droid-camera-tweaks.service` |
| Cellular / 5G (Jio) | **Working (True5G NR!)** | Loaded/selected/activated `/vendor/fsg/rjio_ind.mbn` via custom QMI `PDC` `pdc_tool` (`0x26`/`0x23`/`0x27`); **both** Infinity X 4.2 (`NR_SA` n78) **and Sailfish OS 5.1.0.11 (`Technology: "nr"`, `Name: "Jio (Jio True5G)"`)** connect cleanly! |
| Mobile Data, Hotspot & Browser (Jio IPv4+IPv6) | **Working (Hardened!)** | Bypassed `netmgrd` `event=16`→`event=2` drop with custom QRTR QMI `WDS` daemon (`scripts/wds_up.c`, `14 KB`) on `rmnet_data4` (`mux_id=5`, `metric 50`, `use_tempaddr=0` before `up`, `accept_ra_defrtr=0` on all `rmnet_data*`, per-link DNS via `busctl SetLinkDNS`, `FallbackDNS` only in `50-jio.conf`) + `tayga` CLAT on **`clat4`** (`64:ff9b::/96`, MTU `1372`, ignored by ConnMan via `-I clat,clat4`) via `jio-wds-data.service` (`RestartSec=15`). ConnMan `51-dubai-clat.conf` clears corrupted `nat.v4`/`mangle.v4` on start and re-ensures `MASQUERADE` + `TCPMSS`. `journald` switched to `volatile` (`8M`, rate-limited), `policies-setup.service` masked (`0` failed units), stale `health@2.1` VINTF manifest removed (next boot). **IPv6, IPv4, hotspot DNS proxy, and ON/OFF toggle all verified!** |
| Voice Calls (Jio VoLTE/IMS) | **Working (in + out!)** | Built `ofono-binder-plugin-ext-qti` (`2f4b25f`) with Motorola **+2** `[qti]` HIDL overrides (`callStateChanged_1_1=25`, `callStateChanged_1_2=26`); **outgoing & incoming Jio calls verified working** |
| SMS (Jio) | **Working (in + out!)** | Fixed with `ind.onIncomingImsSms = 28` / `ind.onImsSmsStatusReport = 27` / `req.sendImsSms = 47` / `resp.sendImsSms = 41` in `/etc/ofono/binder.d/qti.conf`; **SMS verified working** |
| Bluetooth | **Working (Audio + Reboot-verified!)** | Built 4 missing native Android 14 vendor HIDL libs (`android.hardware.bluetooth@1.0.so`, `com.dsi.ant@1.0.so`, `vendor.qti.hardware.btconfigstore@1.0/2.0.so`) via `combined-lineage_dubai.ninja` + compiled out-of-tree `hci_vhci.ko` (`CROSS_COMPILE=aarch64-linux-gnu-`, fixing `TPIDR_EL0` canary oops). Enabled `vendor.bluetooth-1-0-qti` (removed `disabled_services.rc.orig`), auto-loaded `hci_vhci`, and unmasked `bluebinder.service`. Verified across reboot — toggle ON, scan/pair, **and Sony headphones A2DP audio from SailTube all working cleanly!** |
| NFC | **Working (Read + Write + Reboot-verified!)** | Built 5 native Android 14 ST21NFC HAL targets (`android.hardware.nfc@1.0/1.1/1.2.so`, `nfc_nci.st21nfc.default.so`, `android.hardware.nfc@1.2-service.st`) in 29s via `combined-lineage_dubai.ninja`; auto-loads `st21nfc.ko` (`reset_gpio=374`, `irq_gpio=377`), runs as `nfc` under `droid-hal-init`. Verified across reboot (`nfcd` → `/nfc0`, auto-powers off when screen blanks). **Real tag read + write verified** via our custom native **NFC Writer** app (`usr/share/dubai-nfc-writer/`, persistent `libgio-2.0` GDBus lock + atomic `WriteData` + byte-for-byte `ReadData` verify, Text/URL/Erase)! |
| GPS / GNSS | **Working (Reboot-verified!)** | Built missing native Android 14 `libgnss.so` (`317K`, `[7/7]` in 33s via `combined-lineage_dubai.ninja`, fixing `SIGSEGV` at `0x8`) + pushed all 8 GNSS configs (`gps.conf`, `izat.conf`, `flp.conf`, `lowi.conf`, `sap.conf`, `gnss_antenna_info.conf`, `apdr.conf`, `xtwifi.conf`) to `/vendor/etc/`. Runs as `gps` under `droid-hal-init`; verified across reboot (`geoclue-hybris` initializes GNSS, AGNSS, AGNSS RIL, Debug interfaces cleanly) |
| Fingerprint (UDFPS) | Deferred | `ets_hal` + live `"UDFPS Sensor"` (`handle=33554434`) confirmed; deferred until display replacement |

## Repository Layout
- `PORTING_LOG.md` — detailed log of fixes, struggles, root causes, and next steps
- `configs/droid-config-dubai/sparse/` — custom Sailfish config overlay (systemd units, early-init, udev rules, ofono, mce, pulse, gst-droid)
- `scripts/` — `build_gstdroid.sh`, `sdk-chroot-dubai`
- `meta/` — `hadk.env`, `Containerfile.android`, `device-props.txt`, `ANTIGRAVITY_HANDOFF.md`, `kickstart/`, `rpm/`

## Safety Rules
- Never flash `abl`, `xbl`, `tz`, `persist`, `modemst1`, `modemst2`, or `fsc`.
- Always confirm before flashing, wiping, or rebooting.
