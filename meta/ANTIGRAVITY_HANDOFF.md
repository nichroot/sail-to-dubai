# Antigravity Handoff — Sailfish OS 5.1.0.11 on Motorola Edge 30 (`dubai`)

Updated: 2026-12-05 (Asia/Kolkata)
Workspace: `/home/nichroot/sail-to-dubai`

## User priorities and safety

- User wants a focused, efficient pass. Avoid repeated speculative service starts and broad probing.
- Focus on core fundamentals and getting the Sailfish display/UI back. **Defer Bluetooth and NFC** if either is consuming time; keep both on the TODO list.
- The phone has physical screen damage: visible lines, a dead touch strip around the middle, and working touch on the right. User has a wired mouse for UI testing and plans to replace the screen if the port succeeds.
- User reports the display was working earlier but is now blank/not working, possibly after the `droid-hal-init` retry. Treat this as a regression. Current live state has **not** been rechecked since the user reported the blank display.
- Do not do blind reboot/flash cycles. User is open to rebooting/flashing if it is genuinely necessary, but expects the exact reason and target explained. They previously warned that rebooting after flashing `boot_a` triggered a bootloop. No reboot or flash was done in the Codex debugging described below.
- Never flash `abl`, `xbl`, `tz`, `persist`, `modemst1`, `modemst2`, or `fsc`.
- User wants confirmed fixes made persistent in the installed Sailfish rootfs/config, not left as runtime-only mounts.

## Original install and known-good milestones (from prior handoff)

- Device: Motorola Edge 30, codename `dubai`, Snapdragon 778G+ (`sm7325`), A/B dynamic partitions. Slot `_a` was active.
- Stock firmware/bootloader: Android 14 (`MBM-3.0-dubai_g-68ad1f84891-250428-U1RDS34.80-40-5-6-ba4fd`). Android build base in workspace: LineageOS 21 / Android 14, `mer-hybris/android` `hybris-21.0`.
- Sailfish target: `5.1.0.11`, aarch64.
- Prior work (before this Codex session) flashed `vendor_boot_a`, `dtbo_a`, and `boot_a` with `hybris-boot.img`; formatted userdata ext4 and extracted Sailfish at `/data/.stowaways/sailfishos`.
- The phone has reached the Sailfish boot screen and previously ran Sailfish `systemd` as PID 1. Kernel/display/touch drivers had loaded. USB RNDIS debug access was available at `192.168.2.15` (host `192.168.2.20`); telnet debug shell was on port `2323` after switch_root.
- Backups are under `backups/` in the workspace. Do not assume they replace a careful recovery plan.

## Workspace landmarks

- `hadk.env`
- `android/rpm/droid-hal-dubai.spec`
- `android/rpm/dhd/droid-hal-device.inc`
- `android/hybris-patches/system/core/0043-hybris-Use-linkerconfig-from-usr-libexec-droid-hybri.patch`
- `hybris/droid-config-dubai/`
- `android/out/target/product/dubai/`
- `rpms/`, `images/`
- Prior detailed handoff supplied by user: `/home/nichroot/.gemini/antigravity/brain/e2d7b81b-02da-435a-81b6-704ed446238b/HANDOFF.md`

## Findings from the last live debug session

Accessed the post-switch_root root shell over `192.168.2.15:2323`. No workspace source files were modified and no image was flashed.

1. The Android runtime path exposure was already present: `/system/bin` and `/system/etc` initially linked into `/usr/libexec/droid-hybris/system`; runtime APEX was mounted under `/apex`; binderfs was mounted.
2. `dmsetup` showed logical partitions: `dynpart-system_a` (`/dev/dm-1`), `dynpart-product_a` (`/dev/dm-0`), and `dynpart-system_ext_a` (`/dev/dm-2`). They were not mounted. `/product` and `/system_ext` were absent, causing `linkerconfig` to fail to read inputs.
3. For diagnosis only, the three partitions were mounted read-only with `ro,noload`. The system partition is system-as-root: its Android system tree is under `/system/system`. Binding `/system/system` over `/system` made `/system/etc/llndk.libraries.txt` and `sanitizer.libraries.txt` accessible.
4. Default invocation of the packaged `linkerconfig` failed because it resolved an incompatible stock `libbase`. It succeeded when run with:
   `LD_LIBRARY_PATH=/usr/libexec/droid-hybris/system/lib64 /usr/libexec/droid-hybris/system/bin/linkerconfig --target /linkerconfig`
   This generated a 4539-byte `/linkerconfig/ld.config.txt` on the current temporary filesystem.
5. The port-built `libbase.so` exists at `/usr/libexec/droid-hybris/system/lib64/libbase.so` (hash `00ee2d956759414c394c675bc9d4dee62eb8454eedf3d2608fef07d55ebf5145`). A read-only bind overlay was placed over `/system/lib64/libbase.so` for diagnosis.
6. A controlled `droid-hal-init` start still failed. The decisive error was:
   `CANNOT LINK EXECUTABLE "/sbin/droid-hal-init": cannot locate symbol "_ZN3fmt3v117vformatENS0_17basic_string_viewIcEENS0_17basic_format_argsINS0_7contextEEE" referenced by "/system/lib64/libfs_mgr.so"`
   This is an ABI/version mismatch: the stock phone `libfs_mgr.so` expects an fmt v11 symbol, while the port's `libbase.so` supplies fmt v10. The port-built `libfs_mgr.so` also exists at `/usr/libexec/droid-hybris/system/lib64/libfs_mgr.so` (595272 bytes; stock `/system/lib64/libfs_mgr.so` was 573360 bytes). **A coherent library-set fix is strongly indicated but has not been implemented or validated.**
7. The installed `droid-hal-init.service` references `/usr/bin/droid/droid-hal-early-init.sh`, which is absent on the phone; `ExecStartPre` is prefixed with `-`, so that missing script was reported but not fatal by itself.
8. The retry failed before a usable display/UI came up. User then reported the display is now blank. Do not state the display is currently working.

## Temporary phone-only state from that session

These were runtime diagnostics, not permanent fixes; no reboot has occurred from Codex to our knowledge. Current status is unverified:

- Read-only mounts of `dynpart-system_a`, `dynpart-product_a`, and `dynpart-system_ext_a`.
- Bind mount of `/system/system` over `/system`, remounted read-only.
- Read-only bind overlay of port `libbase.so` over `/system/lib64/libbase.so`.
- Runtime systemd drop-in `/run/systemd/system/droid-hal-init.service.d/debug.conf` set `Restart=no`.
- `/linkerconfig/ld.config.txt` generated on a temporary filesystem.
- `/dev/dm-user` (empty directory) and `/dev/kmsg_debug` (char 1:11) were removed before the last init attempt so first-stage setup could recreate them. The subsequent init attempt failed at linking.
- The service is known to have failed; its exact current active/failed state and all mounts must be checked read-only before further action.

These mounts, `/run` drop-in, `/linkerconfig` output, and `/dev` runtime state will not persist through reboot. The installed rootfs and earlier flashed boot images are persistent.

## Suggested next pass

1. First do a **read-only, minimal status check** over RNDIS if available: confirm whether the debug shell is reachable, current mounts, `droid-hal-init` state, and recent kernel/system logs. Do not restart the service yet; user reports blank display.
2. Compare the Miami port's published device configuration as a reference for packaging/init/mount patterns: https://github.com/VerdandiTeam/droid-config-miami and its release thread https://forum.sailfishos.org/t/motorola-edge-30-neo-port-from-verdanditeam/29547. Miami is a different device/build base; reuse patterns only, not binaries.
3. Inspect build/package contents and ELF dependencies to ensure `droid-hal-init`, `libfs_mgr`, `libbase`, linkerconfig, and Android support libraries come from one compatible Android build set. Avoid mixing the stock system partition's runtime libraries with port-built binaries.
4. Restore/package the missing early-init script and make mount/runtime setup persistent in source/package configuration. Build and review the resulting RPM/rootfs changes before any phone install.
5. Validate with one controlled live attempt and collect logs. Keep Bluetooth and NFC deferred. Make any proven fix persistent in the Sailfish rootfs/config. Explain any reboot/flash request before doing it.

## Current completion state

- Sailfish install is real and persistent on userdata; the full port is incomplete.
- Sailfish boot screen was reached earlier; the current screen is reported blank.
- Root cause narrowed to incompatible Android runtime libraries plus a missing service script, but no source fix has been made.
- No permanent workspace edits from the Codex debugging session; this handoff is the first durable record of that session.
