# discfw — Snowsky Disc firmware (Buildroot external tree)

Open firmware for the FiiO Snowsky Disc on **Linux 7.4** (Ingenic X2000): MPD to the dual CS43131 DAC, Bluetooth
A2DP, Wi-Fi, an LVGL UI on the round display, touch, keys, battery gauge, RTC, suspend to idle. Built from source with
Buildroot **2026.02.3 LTS**; only the rootfs partition (mtd2) is written, so FiiO's boot loader and stock kernel stay
and the player can always be restored over USB.

**Parked 2026-11-26** (master went back to the stock kernel). Open issues — first a black screen on a battery cold
boot — the images flashed, and how to resume: `../research/MAINLINE.md` § Status.

## Build

```
make            # fetches + verifies Buildroot, applies patches/buildroot, configures disc_defconfig, builds
make menuconfig / make savedefconfig / make br-<target>   # e.g. make br-discui-rebuild
```

A fresh machine needs Buildroot's usual host tools (gcc, g++, make, perl, python3, rsync, unzip, bc, cpio, wget,
file). Everything else is downloaded and checked during the build, nothing binary is kept in this tree:

| Input | From | Checked by |
|---|---|---|
| Buildroot 2026.02.3 | buildroot.org | sha256 (`Makefile`) |
| Linux 7.4-rc4 | git.kernel.org snapshot, + `package/disc-linux/*.patch` | sha256 of the tar stream |
| Wi-Fi calibration, BT patch, stock kernel | FiiO's official V2.57 OTA (decrypted in the build) | sha256 of zip, kernel, rootfs |
| Cypress BCM43430 firmware | linux-firmware 20261124 | sha256 |

Output `output/images/`: `disc-rootfs-96M.bin` (squashfs, LZO, 128 KiB blocks, padded to the writer's 96 MiB: what
gets flashed), `rootfs.squashfs`, `xImage-stock-v257`, `sha256sums.txt`. `board/disc/check-abi.sh` fails the build if
any target ELF is not NaN2008 + FP64.

## Boot

FiiO's U-Boot starts the stock kernel (mtd1) with `init=/linuxrc` on this squashfs. `/linuxrc` sets
`/usr/data/discfw/boot/linux-trying` and starts Linux 7.4 (`/usr/lib/discfw/kernel/vmlinux.bin`) through discjump, a
module for the stock kernel that loads a kernel and jumps to it. 7.4's initramfs mounts the same squashfs under a tmpfs
overlay and runs init; `boot-ok` clears the flag after 30 s or at an orderly shutdown. If 7.4 hangs or crashes, the
watchdog resets the board; `/linuxrc` finds the flag still set after a watchdog reset (CPM RSR), renames it
`linux-failed` and boots the **rescue shell** instead: the stock kernel with only the USB serial shell and the data
partition (`/etc/inittab.rescue`); the screen keeps the boot logo. Hold Power 2 s to switch it off; the next start is
Linux 7.4 again, as after any power-off. `scripts/disc-boot rescue` asks for one.

## Flash and recover

```
scripts/disc-flash check     # image sanity + rollback readiness, no USB
scripts/disc-flash rootfs    # write disc-rootfs-96M.bin to mtd2 (~18 min)
scripts/disc-flash stock     # restore stock V2.57 rootfs (diskos-installer restore-stock, ~20 min)
```

The writer is diskOS's (`diskos_installer.flasher`): `disc-flash` uses `DISKOS_DIR`, else fetches a pinned diskOS into
`dl/` and sets up its pinned Python dependencies (needs `curl`, `python3 -m venv`, diskOS's udev rule). It refuses to
run without a verified diskOS stock backup (`~/.local/share/diskos-installer/stock/`, made once by diskos-installer).
The writer writes only mtd2 and first proves on the device that kernel, recovery kernel and recovery rootfs are FiiO
V2.57, so the same path always restores stock. U-Boot, kernel, recovery, `mac` and `/usr/data` are never written.

Mask-ROM mode: power the Disc off (hold Power 2 s), hold **Volume-Down**, plug USB (screen stays black). It works whatever is on NAND.
To leave it: unplug USB, hold Power ~6 s (the RTC's long-press reset; with USB connected it does nothing).
`scripts/disc-verify` reads mtd2 back and compares every 128 KiB block with the image.

## On the device

- USB serial root shell: `/dev/serial/by-id/usb-discfw_discfw_Serial_discfw-if00` (also UART3 `ttyS3` 115200).
  `scripts/disc-sh 'cmd' ...`, `scripts/disc-sh --push local /tmp/file`. The gadget is bound only while the charger
  sees USB power (`usbpower`).
- Persistent state: `/usr/data/discfw/` on the stock `userdata` UBIFS (mtd7; stock files untouched, never formatted):
  `wifi/`, `bluetooth/`, `ssh/`, `mpd/`, `hostname`, `clock`, `boot/`.
- Wi-Fi: `scripts/disc-wifi add "SSID"` (the WPA key is derived on the host), `remove SSID | list | status | on | off`.
  Hostname `snowsky-disk-XXXX` (Wi-Fi MAC), mDNS `snowsky-disk-XXXX.local` with `_ssh`, `_sftp-ssh`, `_mpd`; NTP after
  each lease, kept in the RTC.
- SSH/SFTP (dropbear + gesftpserver), keys only: `scripts/disc-ssh-key [PUBKEY]`.
- MPD on TCP 6600 (LAN, no password) and `/run/mpd.sock`; resumes paused at the saved position after reboot.
- Bluetooth: `scripts/disc-bt on | scan | pair MAC | connect MAC | forget MAC | list | status | off`. bluez-alsa A2DP
  source (SBC, aptX, aptX HD); `discbt` moves MPD to the `BT` output while a sink is connected.
- Volume: `discctl vol <0..255>|+|- | status` (attenuation in 0.5 dB on both DACs, default 0x50 = −40 dB).
- Keys: play = play/pause; vol± = volume; double vol+/double play = next; double vol− = previous; power short =
  screen off/on (wakes from suspend). The screen blanks after 60 s idle.
- Power off: hold Power 2 s, then let go; the board goes off on the release (a held key would wake it again). The
  kernel does it (`power-hold`: orderly, forced after 10 s), so it works without the UI; the rescue shell has
  `powerkey` for the same.
- Battery: `/sys/class/power_supply/battery`. Suspend to idle: `echo freeze > /sys/power/state` (wakes on Power or an
  RTC alarm); nothing suspends on its own yet.
- Logs: `logread`, `dmesg`.

## Kernel development

```
scripts/kernel-tree [DIR]    # git tree (default ../linux): the package's tarball (tag v7.4-rc4) + its patches
scripts/disc-ml              # build DIR into ../linux-build, jump into it without flashing (via the rescue shell)
scripts/kernel-export [DIR]  # commits after the tag back into package/disc-linux/*.patch
```

`disc-ml`'s initramfs also carries the current rootfs overlay and changed binaries over the flashed rootfs.
`scripts/disc-klog` reads discjump's breadcrumbs and the RAM console of a boot that failed.

## Layout

| Path | What |
|---|---|
| `configs/disc_defconfig` | the Buildroot configuration |
| `package/disc-linux` | kernel: version, download, patches, initramfs + build |
| `package/disc-stock-blobs`, `package/disc-radio-firmware` | firmware from the OTA and linux-firmware |
| `package/discjump`, `src/discjump` | the stock-kernel module that starts 7.4 |
| `package/{discd,discui,lvgl}`, `src/` | volume daemon, UI |
| `board/disc/` | rootfs overlay, initramfs, post-build/post-image, busybox fragment |
| `patches/` | Buildroot and package patches |
| `scripts/` | flashing, device access, kernel dev loop |

## Design

| Piece | Choice | Why |
|---|---|---|
| CPU flags | `BR2_mips_32r5` + NaN2008 + FP64, `-ffp-contract=off` | The XBurst2 FPU is IEEE-2008. |
| libc | uClibc-ng 1.0.57, 32-bit time_t, kernel headers 4.4.302 | The same userland also runs the rescue shell on the stock 4.4 kernel. |
| Init | BusyBox init + mdev, inittab `respawn` for `discd`, `mpd`, `discui`, `discbt` | A crashed daemon restarts alone. |
| Audio | MPD → ALSA `hw:0,0` (plug to S32_LE) | The kernel driver owns rate, mute and DAC power (5 s autosuspend after a stream). |
| UI | `discui`, LVGL 9.6, fbdev with 180° rotation, `lv_evdev` touch, gpio-keys, libmpdclient | The panel is mounted upside down. |
| USB | configfs gadget, ACM only | Root shell. |

## Notes

- **Wi-Fi/BT coexistence** (one radio): Wi-Fi power save stays on (`iw dev wlan0 set power_save on`), or A2DP drops.
- **BlueZ discovery** of dual-mode headsets: `bt pair` scans `bredr` and turns `pairable on` first.
- **NAND read glitch** seen once on stock: a 16-byte burst shifted in one page; squashfs has no data checksums. `guard`
  drops the page cache after ≥ 3 crashes in 10 s.
- **Bad blocks**: 7.4 maps mtd2 straight (`/dev/mtdblock2`); the writer skips bad blocks. On this unit they lie after the
  image. A unit with one inside the image would fail to boot 7.4 and land in the rescue shell.
- **No IPv6**: `mdnsd` is patched to answer AAAA with an NSEC (RFC 6762 §6.1); Avahi on Linux still waits 5 s for AAAA.
- **dropbear** is built without reverse DNS (ISP resolvers never answer PTR for private addresses).
- MPD patches: the period is set before the buffer time; the PCM is reopened after a stop instead of re-prepared.

Background: `../research/MAINLINE.md` and `../research/FROM_SCRATCH.md` (a separate tree).
