[🇬🇧 English](README.md) | [🇨🇳 简体中文](README_zh.md)

# nixos-sheng

Mobile NixOS port for the Xiaomi Pad 6S Pro 12.4 (`sheng`,
Qualcomm SM8550).

![Device](https://img.shields.io/badge/device-Xiaomi%20Pad%206S%20Pro%2012.4-blue)
![Kernel](https://img.shields.io/badge/kernel-7.3.0%20RC-blueviolet)
![NixOS](https://img.shields.io/badge/NixOS-Mobile%20NixOS-5277c3)
![License](https://img.shields.io/badge/license-MIT%20%2B%20third--party%20terms-orange)

This repository is a NixOS-only device port. The maintained flashing path is
the Mobile NixOS Android boot flow: a `boot.img` for the inactive Android slot
and a Mobile NixOS generated ext4 rootfs image for the dedicated `linux`
partition.

## U-Boot / EFI release candidate

Experimental U-Boot now reads a dedicated `linux-boot` ESP from slot B and
offers NixOS generations through systemd-boot. Earlier 7.3.0 candidates passed persistent boot, warm reboot, disconnected cold
boot, powered-off charger insertion into the battery UI, Volume Up + Power into
TWRP, and restoration of the original B-slot image with a full partition hash
check. The latest charger test reached the battery UI without showing U-Boot or
EFI menus. A scoped Linux display clock fix removed
the EFI handoff flash in repeated device runs; release validation remains.
U-Boot directly booted the installed Android A image; ADB reported
`sys.boot_completed=1` and Fastboot still reported slot B. Alpine and Debian
have only passed short EFI PID 1 probes. Direct V4 retains the text menu.
The separate `shengUbootUiPreviewBootimg` offers an [optional UniXNU entry](docs/unixnu-multiboot-plan_zh.md)
and requires a pinned firmware volume digest. The empty probe reached Mu-Silicium on hardware.
A nonempty FAT32 payload also requires a reserved memory window in the firmware, a separate digest
and an exact length. The 208 MiB menu fixture has only passed offline tests. Run `unixnu-fdt`
again after changing builds. Device payload discovery, storage isolation and iPadOS boot remain unverified.
See the [RC build and device acceptance guide](docs/uboot-dualboot-rc_zh.md) for paired artifacts, hardware regressions and rollback. See the [EFI experiment record](docs/uboot-efi-experiment_zh.md)
and [multiboot roadmap](docs/uboot-multiboot-roadmap_zh.md).
The separate [graphical boot image](docs/uboot-ui-entry-preview_zh.md) starts
the UI on normal boots when the application is installed on `linux-boot`.
The DirectV4 image retains its text menu.

An experimental GNOME Live image uses a dedicated `linux-live` partition.
See the [build and boot guide](docs/sheng-live_zh.md) for prerequisites and
pending device acceptance.

If this project helps you, or if you simply want to see NixOS become more real
on mobile devices, please consider giving the repository a star. It helps other
sheng users find the port and makes the late-night boot-image archaeology feel
a little less lonely.

## Boot and offline-charging UI

![NixOS boot animation](docs/assets/boot-flow.gif)

![Offline charging animation](docs/assets/offline-charging.gif)

These previews are rendered by the native framebuffer painter used on the
tablet. The boot loop uses the same NixOS animation before and after the
stage-1 to stage-2 handoff; the charging loop is the actual rounded battery UI.

## Highlights

- Mobile NixOS boot flow for Xiaomi Pad 6S Pro 12.4 (`sheng`)
- Flashable Android `boot_b` image plus dedicated `linux` rootfs image
- Desktop-neutral public flake constructor for private dotfiles repositories
- Optional GNOME image with touch keyboard, rotation, and cover handling
- Stage-1 generation menu on the stable boot path; experimental U-Boot/EFI generation selection
- Android-style offline charging with a framebuffer battery UI and power-key controls
- Wi-Fi, USB-C role/OTG, SSC sensors and RAW camera capture verified on earlier builds
- Native NT36532E input; THP and FPC1553 are disabled by default on the RC kernel

## Status

The first public release is available from
[GitHub Releases](https://github.com/DotRedstone/nixos-sheng/releases/latest).
Some hardware remains partially supported; review the status table and known
issues before flashing.
This candidate pins Linux 7.3.0 at `125eb0c` for the display-clock handoff fix.
The hardware status below describes earlier verified builds unless marked RC;
this integrated candidate has not passed the same device acceptance.

| Area | Status | Notes |
| --- | --- | --- |
| Device framework | Mobile NixOS | Device definition lives in `nixos/hardware/xiaomi-sheng` |
| Kernel | Sheng device kernel | Built from `DotRedstone/linux-sheng` through Nix |
| Boot image | Bring-up | Mobile NixOS Android boot image for `boot_b` |
| RootFS | Mobile NixOS generated rootfs | ext4 image labeled `linux` |
| Display/desktop | Working | 3048x2032 panel, GNOME shell, gjs-osk onscreen keyboard, physical power key toggle, four-way rotation, and cover open/close display control work |
| Debug access | Bring-up | Stage-1/stage-2 ADB is enabled through Mobile NixOS |
| Wi-Fi | Known issue | 2.4 GHz and 5 GHz scanning, connection, and networking were verified previously, but [issue #30](https://github.com/DotRedstone/nixos-sheng/issues/30) reports failures through NetworkManager/nmtui on 0.2/0.3; do not rely on it for unattended installation |
| Bluetooth | Partially working | hci0, bluetooth.service, and Focus Pen HID reconnect work; general pairing, Bluetooth audio, and suspend/resume need wider validation |
| Audio | Partially working | ALSA playback/capture PCM and the userspace path are integrated; repeat playback, recording, and controlled tuning tests are still needed on the release image |
| Cameras | Partially working | front/rear RAW10 frames captured; libcamera, auto exposure, and desktop camera app need integration |
| Sensors | User-space working | accelerometer, proximity, ambient light, and compass work through SSC + iio-sensor-proxy D-Bus |
| Touch and stylus | RC regression | Native NT36532E input remains; the THP procfs ABI and userspace processor are unavailable on this kernel |
| Fingerprint | RC regression | The pinned kernel lacks the FPC1552 resource driver; FPC1553 services are disabled by default |
| Charging | RC pending | Offline charging and standard PD require paired-image validation; the pinned kernel lacks MiPPS authentication hooks |

## Upstream Projects

- [mobile-nixos/mobile-nixos](https://github.com/mobile-nixos/mobile-nixos)
  provides the device framework, stage-1 initramfs, Android boot image builder,
  generated rootfs support, USB gadget setup, and device-port conventions.
- [DotRedstone/sheng-firmware-full](https://github.com/DotRedstone/sheng-firmware-full)
  provides the complete proprietary firmware, ADSP sensor communication configs, and registry.
- [DotRedstone/linux-sheng](https://github.com/DotRedstone/linux-sheng)
  carries the maintained device kernel, drivers, and DTS used by this project.
- [map220v/sm8550-mainline](https://github.com/map220v/sm8550-mainline)
  provides the upstream Xiaomi Pad 6S Pro mainline kernel work.
- [ianchb/xiaomi-mipps-auth](https://github.com/ianchb/xiaomi-mipps-auth)
  provides the userspace authentication daemon for the Xiaomi 120W private fast charging protocol.

The kernel source is configured in `nixos/flake.nix`:

```nix
shengKernelSrc.url = "git+https://github.com/DotRedstone/linux-sheng?ref=codex/fix-sheng-dispcc-handoff&rev=125eb0c0bfb52e1ce3e15c1b8c976031fba09501&shallow=1";
```

## How Boot Works

The tablet still boots like an Android device.

```text
Android bootloader
  -> boot_b / boot.img
       -> sheng kernel
       -> sm8550-xiaomi-sheng.dtb
       -> Mobile NixOS stage-1 initramfs
            -> mounts /dev/disk/by-partlabel/linux
            -> reads nix-path-registration
            -> switches into the selected NixOS system closure

linux partition
  -> Mobile NixOS generated ext4 rootfs
       -> nix/store
       -> nix-path-registration
```

The rootfs image is intentionally not a normal PC-style root directory. Seeing
only `nix/store` and `nix-path-registration` at the top level is expected for
the Mobile NixOS generated rootfs: stage-1 uses that registration data to find
the NixOS system closure and then runs its `init`.

### Boot Generation Menus

The released Android `boot_b` path cannot render a standard bootloader menu, so its `stage-1` initramfs provides a framebuffer generation menu.

The menu appears briefly on every boot and automatically enters the newest
generation after three seconds without input. Run
`sudo sheng-reboot-generation-menu` to reboot to it explicitly.

- Volume keys or external Up/Down arrows move the highlight; holding a key
  repeats movement.
- Power or Enter confirms the selection.
- Manual input pauses the countdown. Confirmation stores the selection and
  performs one quick reboot; the next stage-1 consumes it and skips the menu.
  This preserves a clean Qualcomm SSC registration window even when the user
  spends a long time choosing a generation.

See [`docs/boot-generation-menu.md`](docs/boot-generation-menu.md) for details.

The experimental U-Boot path uses a dedicated `linux-boot` ESP and lists NixOS
generations in systemd-boot. Stage-1 enters the selected EFI generation without
showing the stage-1 menu. On the EFI path, `sudo sheng-reboot-generation-menu`
currently performs a normal reboot through U-Boot and systemd-boot; whether
this command visibly presents the menu still needs on-device confirmation.
Temporary U-Boot boots have
selected generations 97 and 98 on the tablet; generation 99 has also passed
persistent B-slot boot and warm reboot. The boot animation and offline-charging
battery UI were visually
confirmed on the experimental EFI path. Short and held volume-key presses now
move through the EFI menu on-device. The updated U-Boot image has booted from
`boot_b`; flashing the known-good backup and restoring the experimental image
have been tested. Fastboot reboot without a prewritten normal-boot marker
returned to the normal system. The current 7.3.0 candidate's device checks
are summarized above. See
[`docs/uboot-efi-experiment_zh.md`](docs/uboot-efi-experiment_zh.md)
for the architecture, checks, and rollback procedure.
The [multiboot roadmap](docs/uboot-multiboot-roadmap_zh.md) distinguishes the
tested Android A-slot handoff from wider ROM compatibility and other-Linux boot options.

## Repository Layout

```text
.
|-- .github/workflows/
|   |-- kernel.yml          # Builds the Mobile NixOS Android boot image
|   `-- nixos-rootfs.yml    # Builds the Mobile NixOS rootfs image
|-- nixos/
|   |-- flake.nix           # Main Flake entrypoint
|   |-- configuration.nix   # Core OS and system services configuration
|   |-- hardware/           # Hardware Abstraction: DTB, kernel, ALSA, boot
|   |   |-- xiaomi-sheng/   # Mobile NixOS base device definition
|   |   |-- audio/          # ALSA UCM2 hardware audio tuning
|   |   |-- hardware.nix    # NixOS hardware module configurations
|   |   `-- mobile.nix      # Mobile NixOS Stage-1 configurations
|   |-- modules/            # Custom NixOS modules & services (MiPPS auth etc.)
|   |-- home/               # User-level Home Manager configurations
|   |-- profiles/           # High-level desktop profiles (GNOME, etc.)
|   |-- packages/           # Custom package derivations
|   |-- patches/            # Boot-flow Ruby patches
|   `-- scripts/            # Target-side execution scripts
|-- scripts/
|   `-- inspect-bootimg.sh  # Offline boot.img/initrd inspection helper
`-- build-nixos-rootfs.sh
```

## Repository Responsibility

This repository owns the reusable sheng platform: kernel, DTB, firmware,
Mobile NixOS boot flow, hardware services, rootfs layout, and an optional
GNOME profile. It also builds public test images with a disposable default
user.

Personal users, credentials, applications, Home Manager configuration, and
private settings such as hostname, locale, and time zone belong in a separate
dotfiles flake. Downstream flakes should use
`nixos-sheng.lib.aarch64-linux.mkShengSystem` rather than importing a Mobile
NixOS module into an ordinary `nixpkgs.lib.nixosSystem` evaluation.

```nix
{
  inputs.nixos-sheng.url =
    "github:DotRedstone/nixos-sheng?dir=nixos";

  outputs = { self, nixos-sheng, ... }@inputs: {
    nixosConfigurations.sheng =
      nixos-sheng.lib.aarch64-linux.mkShengSystem [
        { _module.args.inputs = inputs; }
        ./hosts/sheng/configuration.nix
      ];
  };
}
```

`mkShengSystem` provides the desktop-neutral sheng platform. Use
`mkShengGnomeSystem` only when the downstream configuration explicitly wants
the repository's GNOME profile. `mkShengMinimalSystem` remains as a
compatibility alias for `mkShengSystem`. Public constructors do not create a
user or install the repository's Home Manager profile.

A complete private-flake starting point is available in
[`examples/sheng-dotfiles`](examples/sheng-dotfiles).

## Build With GitHub Actions

Open the Actions tab and run these workflows on the `sheng` branch:

- `Build Sheng Kernel`: builds `boot_sheng_nixos.img`.
- `Build NixOS RootFS`: builds the flashable `nixos-sheng-*.img`.
- `Check Public Flake`: verifies the public constructors and committed lock
  file.

Kernel and RootFS builds only upload artifacts. Disable `upload_artifact`
for a build-only check. Before publishing, record all three accepted builds in
the `SHENG_RELEASE_APPROVAL` repository variable. `Publish Release` requires an
existing version tag at the approved commit for both tag pushes and manual runs.
The separate `create_tag_only` option creates a tag without publishing.
For Linux 7.3 candidate builds, use the same commit for boot and both rootfs
variants. See the [Mobile NixOS candidate guide](docs/mobile-nixos-7.3-rc_zh.md)
for workflow inputs, optional EFI pairing, and rollback.

Formal release rootfs images are published as split ZIP archives for Windows
users. Download every volume for the chosen variant, such as
`rootfs-minimal.z01`, `rootfs-minimal.z02`, and `rootfs-minimal.zip`, then open
the `.zip` file with Bandizip, 7-Zip, WinRAR, or another split-ZIP compatible
tool to extract the directly flashable `.img`.

## Local regression

Run `bash scripts/sheng-local-ci.sh --quick` for host tests or
`bash scripts/sheng-local-ci.sh` to include the [DirectV4 and Preview sandbox64 tests](docs/ci-merge-readiness_zh.md)
and the native offline flake check.
Hardware tests are excluded. See the [CI audit](docs/ci-audit-2026-12-19_zh.md)
for dependencies, exit codes and release checks.

## Local Build

Local builds require an aarch64 Linux environment with Nix flakes enabled.

Update the flake lock when inputs need to be refreshed:

```bash
nix flake lock ./nixos
```

Build the boot image:

```bash
nix build ./nixos#mobileAndroidBootimg -o out/mobile-bootimg
```

Build the flashable Mobile NixOS rootfs image:

```bash
nix build ./nixos#mobileRootfsImage -o out/mobile-rootfs
```

Build the installed GNOME stage-2 system used by `nixos-rebuild`:

```bash
nix build ./nixos#nixosConfigurations.sheng.config.system.build.toplevel
```

Build all Mobile NixOS fastboot-facing images in one output:

```bash
nix build ./nixos#mobileFastbootImages -o out/mobile-fastboot
```

Build and copy the rootfs image into `out/nixos-sheng-*.img`:

```bash
./build-nixos-rootfs.sh
```

The wrapper runs without root privileges. The raw ext4 image and exported image
must have a byte length equal to the ext4 block count multiplied by 4096.
The Nix tree is owned by root, except the store directory itself
(`0:30000`); CI checks every inode under `/nix` on a read-only mount.
An explicit `IMAGE_SIZE` is rounded up to 4096 bytes and validated before the
final filename is published. Run the host-native packaging regression check
with `nix build ./nixos#checks.x86_64-linux.rootfsImagePackaging --no-link`
on x86_64 (use `aarch64-linux` on ARM64).

`fullRootfsImage` is kept as a compatibility alias for older commands. It points
to the same Mobile NixOS generated rootfs as `mobileRootfsImage`.

## Flashing

For the U-Boot candidate, follow the [RC guide](docs/uboot-dualboot-rc_zh.md). The commands below are for the legacy Mobile NixOS boot path only; do not erase `dtbo_b` for U-Boot Android direct boot.

For a dual-boot test on slot `b`, keep Android on the other slot and flash only
the inactive slot boot image plus the dedicated `linux` rootfs partition:

```bash
fastboot erase dtbo_b
fastboot flash boot_b out/mobile-bootimg
fastboot flash linux out/nixos-sheng-YYYYMMDD_HHMMSS.img
fastboot --set-active=b
fastboot reboot
```

If you built the rootfs directly with `nix build ./nixos#mobileRootfsImage`, the
file to flash is the generated `rootfs.img`:

```bash
fastboot flash linux out/mobile-rootfs/rootfs.img
```

If stage-1 code or the Android boot configuration changed, rebuild and flash
`boot_b`. If only the NixOS userspace/rootfs changed, rebuild and flash
`linux`.

A rare missing-5-GHz state has been observed after the first boot of a fresh
flash and recovered after a normal soft reboot. It is not reproducible enough
to make a mandatory reboot part of the normal installation. If it occurs,
capture `dmesg`, `journalctl -b -u NetworkManager`, and `iw dev` before
rebooting.

Do not flash `userdata`. Firmware, packages, systemd units, users, and other
rootfs content live in the `linux` partition; flashing only `boot_b` does not
update `/lib/firmware`.

After the initial flash, normal stage-2 configuration changes can be built,
tested, switched, and rolled back directly on the tablet with
`nixos-rebuild`. Kernel, DTS, stage-1 initrd, and boot command-line changes
still require a separately built and flashed `boot_b` image. See
[`docs/nixos-rebuild.md`](docs/nixos-rebuild.md) for the safe workflow.

The generated rootfs filesystem can be smaller than the dedicated `linux`
partition. A matching boot image expands it automatically in stage-1 before
the first rootfs mount. See
[`docs/linux-partition-resize.md`](docs/linux-partition-resize.md) for
verification and the rescue fallback.

## Firmware, Sensors, and USB-C

USB-C host mode and various sensors on sheng heavily depend on the complete Qualcomm remoteproc firmware (including ADSP and CDSP).
Since NixOS is stateless, we introduced [sheng-firmware-full](https://github.com/DotRedstone/sheng-firmware-full) to manage all proprietary files, and configured the system to mount the native Android `persist` partition to provide the registry required by the DSP sensors.

Sensors currently use the Qualcomm SSC user-space path. `iio-sensor-proxy`
exposes accelerometer, proximity, ambient light, and compass data over D-Bus.
This does not create kernel IIO sysfs nodes, so an empty
`/sys/bus/iio/devices` directory is expected for the current implementation.

For the full dependency chain, offline rootfs checks, runtime verification commands, and common failure signatures, see:
- [docs/sheng-firmware-and-usbc.md](docs/sheng-firmware-and-usbc.md)
- [docs/sensors-ssc-userland.md](docs/sensors-ssc-userland.md)
- [docs/nixos-rebuild.md](docs/nixos-rebuild.md)
- [docs/install-dualboot.md](docs/install-dualboot.md)
- [docs/linux-partition-resize.md](docs/linux-partition-resize.md)
- [docs/boot-generation-menu.md](docs/boot-generation-menu.md)
- [docs/camera-raw-capture.md](docs/camera-raw-capture.md)
- [docs/mipps-120w.md](docs/mipps-120w.md)
- [docs/offline-charging.md](docs/offline-charging.md)
- [docs/release-readiness.md](docs/release-readiness.md)
- [docs/performance-tuning.md](docs/performance-tuning.md)
- [docs/kernel-optimization-log_zh.md](docs/kernel-optimization-log_zh.md)
- [docs/sheng-optimization-post-draft_zh.md](docs/sheng-optimization-post-draft_zh.md)

## License and third-party material

Original project material authored by DotRedstone is licensed under the
[MIT License](LICENSE). Third-party source code, Linux kernel code and patches,
firmware, binaries, and trademarks remain under their respective terms; see
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

The device-specific firmware used by this port is proprietary. Its presence in
a public source repository does not by itself grant redistribution permission.
Anyone distributing prebuilt images is responsible for confirming permission
for every included binary in their jurisdiction. The lowest-risk distribution
model is source-only, with users supplying firmware extracted from devices they
own.

Rights holders can request review of affected files or release artifacts
through GitHub; see `THIRD_PARTY_NOTICES.md`. This project is not affiliated
with or endorsed by Xiaomi, Qualcomm, or other component vendors.

## Debugging

ADB is enabled through `mobile.adbd.enable`. During a successful transition,
stage-1 ADB may briefly disconnect while stage-2 takes over USB gadget setup.

To inspect a generated boot image offline:

```bash
scripts/inspect-bootimg.sh out/mobile-bootimg
```

The helper prints `/etc/boot/config`, initrd applets, and key boot flags such as
`boot_as_recovery`, `splash.disabled`, rootfs mount settings, and USB features.

## Test-image Credentials

RootFS CI generates separate random passwords for the test user and root,
discards the plaintext and writes only yescrypt hashes to the public image.
Do not supply personal credentials. The repository default has no password.
Both configurations allow local automatic login and passwordless sudo for
the test user, with SSH password authentication and root login disabled.
Replace this profile with private downstream users for long-term use.

## Disclaimer

This is an experimental Mobile NixOS port. Following the documentation should
keep the process predictable, but flashing, partitioning, and slot switching
still carry real risk. Back up your data and make sure you understand every
command before running it.

The project is not responsible for boot failures, data loss, partition damage,
or hardware problems caused by user error, skipped steps, incorrect partition
targets, device variation, or experimental drivers. Source code, instructions,
images, and other artifacts are provided as-is without warranty.
