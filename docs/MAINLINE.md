# Mainline Linux port (parked)

One goal of discfw is to replace FiiO's 4.4.94 kernel with mainline Linux. A port to **Linux 7.4** (2026-11-25 and 2026-11-26) has almost the same features as discfw on the stock kernel. The work on it **stopped** on 2026-11-26 because boots from NAND were not reliable. You can continue it later from the branch **`kernel-74`** of this repository.

The branch starts from the first discfw version. Thus it does not have the current UI, discsys or the battery work. Its README links to research notes that are not published. This page replaces those notes.

## What worked

- **Boot:** FiiO's boot loader starts the stock kernel. The port does not write mtd1. `/linuxrc` loads `discjump`, a module for the stock kernel that loads Linux 7.4 and jumps to it. If 7.4 does not confirm a good boot, the watchdog resets the player. The next boot then starts a rescue shell on the stock kernel.
- **Kernel:** kernel.org v7.4-rc4 with 57 patches in `package/disc-linux/`. The platform code comes from [datel-os/k1-linux](https://github.com/datel-os/k1-linux), a kernel for the Creality K1, which also has an X2000.
- **NAND:** a mainline SFC driver from the HiBy R1 (X1600) work, with support for the XT26G02C. Each partition gave the same bytes as on the stock kernel. The user data (UBIFS on UBI) mounted read-write. Writes were tested on a scratch area.
- **Audio:** a new `x2000-as` ASoC driver (AS-DMA → BAIC3) with fractional I2S clocks, and the mainline `cs43130` driver in dual-mono mode. The rates from 32 kHz to 384 kHz played correctly. The register values are the same as on the stock kernel. MPD used 1.5 % CPU for FLAC.
- **Display and input:** new drivers for the X2000 DPU, the MIPI DSI glue, the ST77916 panel and the PWM backlight. Touch uses `cst816x`, and the buttons use `gpio-keys`.
- **Radios:** Wi-Fi with `brcmfmac` and the Cypress firmware from linux-firmware. Only the board calibration is FiiO's. Bluetooth with `hci_bcm` at 3 Mbaud, with A2DP to Bluetooth headphones.
- **Power:** the 2 CPU threads, cpufreq from 200 MHz to 1200 MHz, and clocks and power rails off when idle. Suspend to idle, with wake from the RTC and from the Power button. The battery current was approximately 85 mA when idle with the screen off and Wi-Fi on. It was approximately 171 mA during playback with the screen on.
- **Fewer blobs:** no FiiO kernel modules and no stock user space. Only these parts are FiiO's: the boot loader, the stock kernel as the first stage, the Wi-Fi calibration and the Bluetooth patch.

## Open issues

1. **Black screen after a cold boot on battery power.** If you power on without USB, the logo shows, and then the screen is black with the backlight on. The system runs, but the main loop of the UI does not run. The UI recovers a few seconds after you connect USB. The cause is not known.
2. Some fixes were not checked on the player:
   - The power-hold on battery power.
   - The microSD card on repeated cold boots.
   - The Power button in the rescue shell.
   - Rescue only after a watchdog reset.
3. The port does not map bad blocks in mtd2: 7.4 reads `/dev/mtdblock2` directly. This works only while the image contains no bad block. On the test player, the first bad block is 220, at 27.5 MiB. The current image with the 7.4 kernel is larger than that.
4. The stock kernel still runs first and sets up the charger, the fuel gauge and the USB-C chip. To remove the stock kernel from the chain, 7.4 must have support for the battery profile of the fuel gauge and for the USB-C chip. discd already controls the charger over I2C. Also, 7.4 must be written to mtd1. The writer of the flasher app can be the base for that write. Mask-ROM mode is still available to go back.
5. Not done: long playback tests, skip stress tests, and a suspend policy in user space.
6. The current user space (discd, discsys, discui) uses interfaces that only the stock kernel has:
   - The DAC ioctls.
   - The button gestures.
   - The screen sleep ioctls.
   - The sysfs files of the USB-C chip.

   On 7.4, each of these must have a second backend. These items are also missing on 7.4:
   - S/PDIF output.
   - USB host audio for an external USB DAC.
   - The RTC. FiiO's driver marks it in a different way.
7. In the 7.4 device tree, the hardware random number generator is disabled.

## Build and resume

The build downloads all its inputs and checks them by SHA-256:

- Buildroot.
- The kernel.org v7.4-rc4 snapshot.
- linux-firmware 20261124, for the Cypress files.
- FiiO's V2.57 update file.
- diskOS, for the write to the NAND.

To continue the work, run these commands:

```
git checkout kernel-74
rm -rf output
make
scripts/disc-flash rootfs
```

You must run `rm -rf output` because the 2 branches build different packages. Start with open issue 1. `scripts/kernel-tree` makes a kernel git tree from the patches. `scripts/disc-ml` builds a kernel and boots it on the player without a write to the NAND. For this, the NAND must contain the image of the branch.

You must build each kernel for this player for MIPS32r2, with `MIPS_O32_FP64_SUPPORT`. A MIPS32r5 kernel does not work, because the CPU does not have the `eretnc` instruction. For the Power button and mask-ROM mode, refer to [HARDWARE.md](HARDWARE.md#mask-rom-mode-and-the-power-button).

## Credits and related work

- [datel-os/k1-linux](https://github.com/datel-os/k1-linux): a mainline kernel for the X2000 in the Creality K1. The port uses its platform, clock, interrupt, SMP, UART, MMC, I2C, watchdog and RTC code.
- [mgcrea/hiby-r1-linux](https://github.com/mgcrea/hiby-r1-linux): a mainline kernel for the HiBy R1 (X1600E). The HiBy R1 has the same CS43131, CST816 and AP6212 chips. The SFC driver also comes from this kernel.
- [goldelico/letux-kernel](https://github.com/goldelico/letux-kernel): `x2000.dtsi` and the upstream X2000 branches.
- The XT26G02C SPI NAND patch from OpenWrt.
