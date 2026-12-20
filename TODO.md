# TODO

[English](TODO.md) | [简体中文](TODO_zh.md)

The `sheng` mainline at `596b08b` pins Linux 7.3.0 (`125eb0c`).
Earlier device results apply only to the builds tested. The
[v0.4.0 draft and acceptance checklist](docs/releases/v0.4.0-draft_zh.md)
remain pending hardware sign-off.

## Legend

- `[x]` Verified on sheng
- `[~]` Integrated or tested offline, awaiting device validation or wider coverage
- `[ ]` Not complete
- `[-]` Deliberately out of scope

## Earlier device results

- [x] Mobile NixOS Android boot flow using an inactive `boot` slot and a
  dedicated ext4 `linux` partition.
- [x] Writable rootfs, offline stage-1 fsck/resize, ext4 health monitoring, and
  device-side `nixos-rebuild` generation switching.
- [x] GNOME, gjs-osk, four-way rotation, cover handling, touch input, and power
  key display control.
- [x] Earlier builds connected on both Wi-Fi bands and supported USB-C role
  detection, OTG and standard USB-PD.
- [x] Qualcomm SSC accelerometer, proximity, ambient light, and compass through
  `iio-sensor-proxy` D-Bus.
- [x] Front and rear RAW10 camera capture through V4L2/CAMSS.
- [x] After a manual stage-1 generation selection, the next boot skipped the menu
  and SSC/IIO started with `NRestarts=0`.
- [x] The earlier `3c61b05` Preview booted Android A from NixOS and returned
  to NixOS on reboot. The one-shot request was cleared.

## Linux 7.3.0 validation

- [~] Recheck GNOME and the desktop-neutral system on the release images.
  Validate generation switching, rotation, cover handling and SSC startup.
- [~] Check the [stage-1 menu](docs/boot-generation-menu.md) on the panel.
  Verify the three-second timeout, paging, key repeat and confirmation.
- [~] The WCN7850 `c7-00108` firmware passed dual-band scan tests. Verify
  association, address assignment, connectivity and reconnect on each band.
- [~] Verify native NT36532E touch and Focus Pen pressure, tilt, hover and
  buttons, including palm rejection in drawing apps. The THP userspace processor is disabled by default because the
  pinned kernel lacks its procfs interface.
- [ ] Restore FPC1552 kernel support before retesting FPC1553 enrollment,
  verification and wake-unlock. The services are disabled by default.
- [~] Earlier builds passed Bluetooth startup and Focus Pen HID reconnection.
  Retest discovery and pairing on the candidate.
- [~] ALSA playback and capture devices enumerate and the audio userspace is
  integrated; repeat playback/recording and subjective tuning need controlled
  tests on the release image.
- [ ] Restore the missing MiPPS kernel interface before retesting proprietary
  fast charging. Earlier authentication results do not establish sustained power.
- [~] Computer C-to-C charging follows the USB data-port current limit; improve
  only with evidence that the host and charger firmware allow a higher mode.
- [~] libcamera, automatic exposure, and a polished desktop camera application
  are not complete even though RAW capture works.
- [~] The zram and user-slice OOMD policy is integrated; collect matching
  before/after PSI, compression, temperature, and application-survival reports
  on sheng before claiming a performance improvement.

## Release blockers

- [ ] Build boot, minimal and GNOME rootfs from one commit. Bind each
  [artifact to its accepted run](docs/mobile-nixos-7.3-rc_zh.md#签收三组附件)
  and verify hashes, module ABI, ext4 features and recovery backups.
- [ ] Run at least three minimal boots, including cold and warm boots.
  Check system health, failed units, coredumps, writable rootfs and UFS errors.
- [~] Verify the minimal console masks and tty3 login on hardware. Check
  KMSCON display wake with the power key on minimal. Test the curved
  offline charging UI on both rootfs variants. System suspend and hibernation remain disabled.
- [ ] Review firmware and binary redistribution rights for every release.

## Optional U-Boot / EFI acceptance

- [~] [DirectV4 and Preview](docs/uboot-ui-entry-preview_zh.md) passed sandbox
  tests. Repeat ABL slot switching, 32/96-entry UFS detection and the Android A
  round trip on each build. Check recovery and one-shot request consumption.
- [~] Verify the graphical menu on the panel, including countdown, touch,
  maintenance keys, DMA handoff and display continuity across EFI handoff.
- [~] Test generation sync, interrupted updates and optional EFI app rollback
  on the device. Confirm the ESP manifest and default entry remain valid.

## Follow-up Work

- [ ] Add libcamera tuning/IPA integration and a desktop camera path.
- [ ] Test Bluetooth audio profiles. Validate [suspend and resume](docs/sheng-suspend-audit_zh.md)
  separately before enabling system sleep.
- [ ] Run repeatable speaker and microphone A/B tests with the same
  PipeWire/WirePlumber state and publish the test method.
- [ ] Expand charger/cable/temperature coverage with an external power meter.
- [ ] Decode the remaining Xiaomi proximity payload warning and expose gyro
  only if an application needs it.
- [ ] Improve recovery documentation and automate collection of a sanitized
  release-candidate health bundle.
- [-] A kernel IIO bridge is not required while the SSC + D-Bus path satisfies
  the desktop; revisit only for software that strictly requires IIO sysfs.
