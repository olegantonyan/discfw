# Mainline Linux port (parked)

One goal of discfw is to replace FiiO's 4.4.94 kernel with mainline Linux. A port to **Linux 7.4** (2026-11-25/26) reached almost the same features as discfw on the stock kernel. It was **parked** on 2026-11-26 because boots from NAND were unreliable. The work is on the branch **`kernel-74`** of this repository.

Master was merged into the branch on 2026-12-06: one image carries both paths. `/linuxrc` starts Linux 7.4; a trial image and the boot after a failed 7.4 boot run the image on the stock kernel, `disc-boot rescue` a rescue shell. Not yet built or run on the device.

## What worked

- **Boot:** FiiO's boot loader starts the stock kernel (mtd1 is never written). `/linuxrc` loads `discjump`, a stock-kernel module that loads Linux 7.4 and jumps to it. If 7.4 does not confirm a good boot and the watchdog resets the board, the next boot runs discfw on the stock kernel.
- **Kernel:** kernel.org v7.4-rc4 plus 57 patches in `package/disc-linux/`. Platform code from [datel-os/k1-linux](https://github.com/datel-os/k1-linux) (Creality K1, also X2000).
- **NAND:** a mainline SFC driver (from the HiBy R1 X1600 work) plus XT26G02C support. Every partition read byte for byte the same as on the stock kernel. UBI/UBIFS user data mounted read-write; writes were tested on a scratch area.
- **Audio:** a new `x2000-as` ASoC driver (AS-DMA → BAIC3) with fractional I2S clocks, and the mainline `cs43130` driver in dual-mono mode. 32–384 kHz worked; register values match stock; MPD used 1.5 % CPU for FLAC.
- **Display and input:** new X2000 DPU, MIPI DSI glue, ST77916 panel and PWM backlight drivers; `cst816x` touch; `gpio-keys`.
- **Radios:** Wi-Fi with `brcmfmac` and Cypress firmware from linux-firmware (only the board calibration is FiiO's). Bluetooth with `hci_bcm` at 3 Mbaud. A2DP to headphones.
- **Power:** both CPU threads, cpufreq 200–1200 MHz, clocks and power rails off when idle, suspend to idle with RTC and Power wake. Battery current: about 85 mA idle with the screen off and Wi-Fi on, about 171 mA playing with the screen on.
- **Fewer blobs:** no FiiO kernel modules and no stock user space. Only the boot loader, the stock kernel (as first stage), the Wi-Fi calibration and the Bluetooth patch are FiiO's.

## Open issues

1. **Black screen on a cold boot from battery.** Power on without USB: the logo, then a black screen with the backlight on. The system runs, but the UI's main loop does not. The UI recovers within seconds after USB is plugged in. Not diagnosed.
2. Fixes never checked on the device: power-hold on battery, SD on repeated cold boots, the rescue shell's power key, rescue only after a watchdog reset.
3. Bad blocks in mtd2 are not mapped (7.4 reads `/dev/mtdblock2` directly). This works only while no bad block is inside the image. On the test unit the first bad block is 220 (27.5 MiB), and the current image plus the 7.4 kernel is larger.
4. The stock kernel still runs first and sets up the charger, gauge and USB-C chip. To drop it, the gauge's battery profile and the USB-C chip need 7.4 support (discd already drives the charger over I2C), and 7.4 must be written to mtd1. The flasher's own writer is the base for that; mask-ROM mode stays the way back.
5. Not done: long playback and skip stress tests, a suspend policy in user space.
6. User space picks its backend at run time. On 7.4: discd sets the DAC volume through the `cs43130` mixer (the driver owns rate, mute and power); discsys reads `gpio-keys` as plain presses and sleeps the screen with an FB blank plus touch `inhibited`; S95audio points ALSA at PCM 0; S35radio probes the radios again once FiiO's calibration and Bluetooth patch are mounted from mtd4. Still stock-only: charger, gauge and USB-C (discd `power.c`, `usbhost.c`), the 3.5/4.4 mm jack detect, S/PDIF out, USB host audio, USB storage/DAC modes, the RTC (FiiO's driver marks it differently).
7. The 7.4 device tree leaves the hardware random number generator disabled.

## Build and resume

All inputs are downloaded and checked by SHA-256: Buildroot, the kernel.org v7.4-rc4 snapshot, linux-firmware 20261124 (Cypress files), FiiO's V2.57 update file, and diskOS for flashing.

```
git checkout kernel-74
rm -rf output
make
scripts/disc-flash rootfs
```

`rm -rf output` is needed because the two branches build different packages. Start with open issue 1. `scripts/kernel-tree` creates a kernel git tree from the patches. `scripts/disc-ml` builds a kernel and boots it on the player without flashing (it needs the branch image on NAND).

Any kernel for this board must be built for MIPS32r2 with `MIPS_O32_FP64_SUPPORT`: a MIPS32r5 kernel fails because the CPU lacks `eretnc`. Power key and mask-ROM facts: [HARDWARE.md](HARDWARE.md#mask-rom-mode-and-the-power-button).

## Credits and related work

- [datel-os/k1-linux](https://github.com/datel-os/k1-linux): mainline kernel for the X2000 in the Creality K1 (platform, clocks, interrupts, SMP, UART, MMC, I2C, watchdog, RTC).
- [mgcrea/hiby-r1-linux](https://github.com/mgcrea/hiby-r1-linux): mainline kernel for the HiBy R1 (X1600E) with the same CS43131, CST816 and AP6212 chips, and the SFC driver.
- [goldelico/letux-kernel](https://github.com/goldelico/letux-kernel): `x2000.dtsi` and upstream X2000 branches.
- OpenWrt's XT26G02C SPI NAND patch.
