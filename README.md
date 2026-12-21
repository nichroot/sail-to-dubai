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
| Boot / `systemd` / UI (`lipstick`) | Working | Persistent on `userdata` (`/data/.stowaways/sailfishos`) |
| USB RNDIS / telnet debug | Working | `192.168.2.15:2323` |
| Touchscreen (`goodix_ts` / `gt9916S`) | Working | Fixed via `droid-touch-fw.service` (reloads `goodix_brl_mmi` with `firmware_class.path=/vendor/firmware`) |
| Haptics (`vibrator`) | Working | Fixed permissions via `droid-vibrator-perms.service` |
| Camera / Flash / Video | Partial | Photos, flash, and video save/playback work; lag/microstuttering remains |
| Cellular registration (Jio 4G) | Working | `/ril_0` registered on `Jio (JIO 4G)` (`lte`, `405-862`) after `/vendor/rfs` symlinks fix |
| Mobile Data (Jio IPv4+IPv6) | Working | `jionet` set to `ipv6` + CLAT (`tayga`) fixed via `51-dubai-clat.conf` |
| Voice Calls (Jio VoLTE/IMS) | Blocked | `IpMultimediaSystem` `Registered: false`; no carrier MBN selected (`rjio_ind.mbn` not loaded) |
| SMS (Jio) | Blocked | Requires IMS on Jio; `MessageManager` `Bearer=ps-preferred` is `NotImplemented` |
| Bluetooth / NFC | Deferred | Intentionally deferred until core phone features are done |

## Repository Layout
- `PORTING_LOG.md` — detailed log of fixes, struggles, root causes, and next steps
- `configs/droid-config-dubai/sparse/` — custom Sailfish config overlay (systemd units, early-init, udev rules, ofono, mce, pulse, gst-droid)
- `scripts/` — `build_gstdroid.sh`, `sdk-chroot-dubai`
- `meta/` — `hadk.env`, `Containerfile.android`, `device-props.txt`, `ANTIGRAVITY_HANDOFF.md`, `kickstart/`, `rpm/`

## Safety Rules
- Never flash `abl`, `xbl`, `tz`, `persist`, `modemst1`, `modemst2`, or `fsc`.
- Always confirm before flashing, wiping, or rebooting.
