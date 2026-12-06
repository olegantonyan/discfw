# discfw-flasher

[![OmniPackage repositories badge x86_64](https://repositories.omnipackage.org/discfw-flasher/nightly/badge.svg)](https://repositories.omnipackage.org/discfw-flasher/nightly/install.html)
[![OmniPackage repositories badge aarch64](https://repositories.omnipackage.org/discfw-flasher/nightly-aarch64/badge.svg)](https://repositories.omnipackage.org/discfw-flasher/nightly-aarch64/install.html)

One program for Linux, macOS and Windows. It installs discfw on the FiiO Snowsky Disc, updates it, or puts the stock
firmware back. Start it without arguments to get a window. Give it a command to use it in a terminal.

## What it does

| Task | Player | Time |
|---|---|---|
| Install discfw | in mask-ROM mode | 1–2 minutes |
| Update discfw | runs discfw in Player mode | 1–2 minutes |
| Restore stock | in mask-ROM mode | about 3 minutes (estimate) |

Mask-ROM mode: turn the player off, hold Volume Down, plug in USB, release after 3 seconds. The screen stays black.
After a full write, unplug USB and hold Power for about 6 seconds.

All tasks write only the system partition (`mtd2`). The boot loader, the kernels and the recovery system are never
written. If a write fails, write again in mask-ROM mode.

macOS and Windows binaries and the discfw image `discfw-DATE-COMMIT.squashfs`: the [nightly release](https://github.com/olegantonyan/discfw/releases/tag/nightly) (built on every push to `master`). Linux: [packages](#linux-packages).

## Commands

```
discfw-flasher install IMAGE      full write in mask-ROM mode
discfw-flasher update IMAGE       update a player that runs discfw
discfw-flasher restore-stock      full write of FiiO's V2.57 system (--zip FILE: use a downloaded FiiO update)
discfw-flasher probe              mask-ROM mode, read only: check the player, write nothing
discfw-flasher check IMAGE        check an image file
discfw-flasher udev --install     Linux: allow USB access without root
discfw-flasher gui IMAGE          open the window with an image already chosen
```

`IMAGE` is a discfw image (`*.squashfs`): `discfw-DATE-COMMIT.squashfs` from the nightly release, or `output/images/rootfs.squashfs` from your own build. Instead of `IMAGE`, `--latest` downloads the newest image from GitHub. In the window, Download latest does the same. Add `--yes` to skip the question before a write.

## How a full write works

1. The boot ROM loads a RAM loader (from diskOS) and our writer (`writer/`).
2. The writer accepts only a NAND chip FiiO's V2.57 kernel supports, then checks by SHA-256 that the kernel and the
   recovery system are FiiO V2.57. If not, it stops before it writes anything.
3. The image is uploaded. Only the used part is sent (about 22 MB for discfw). The writer checks its SHA-256.
4. The writer finds bad blocks by the stock kernel's rule, so the kernel finds every block where it expects it. It
   skips blocks that already hold the same data and writes the rest. It reads back every written block and writes
   again any page whose ECC status the stock kernel would refuse.
5. At the end it reads the whole image back and checks its SHA-256.

The writer works in short steps, so the program shows real progress and knows when it is done.

## Update

The same as `scripts/disc-update`. The image is copied to the player, the player starts it once from `/usr/data`, and
then `discflash` writes only the blocks that changed. The player must be in Player mode (USB DAC mode has no console).
On Windows the player needs a discfw image built on 2026-12-02 or later (USB class `0xef 02 01`).

## USB access

- Linux: the package installs `udev/70-discfw.rules`. Without the package, the window offers to install it, or run `discfw-flasher udev --install`.
- macOS: nothing to install.
- Windows: the window offers to install Microsoft's WinUSB driver for mask-ROM mode (needs administrator rights).

## Linux packages

For Debian, Ubuntu, Fedora, openSUSE, AlmaLinux, Rocky Linux, Mageia, Arch and Manjaro, built on every push to `master` that changes the flasher: [x86_64](https://repositories.omnipackage.org/discfw-flasher/nightly/install.html), [aarch64](https://repositories.omnipackage.org/discfw-flasher/nightly-aarch64/install.html). Choose your distribution there and follow the steps. The package adds the udev rule, a menu entry and the icon.

Linux Mint uses Ubuntu's packages: choose the Ubuntu release it is based on (Mint 23: Ubuntu 26.04, Mint 22: Ubuntu 24.04, Mint 21: Ubuntu 22.04, Mint 20: Ubuntu 20.04; LMDE 6: Debian 12, LMDE 7: Debian 13).

### Empty window

The window needs a GPU with Vulkan or OpenGL. If it opens empty, run `RUST_LOG=info discfw-flasher` in a terminal: it lists the GPUs it found and the one it chose. 
The command line works without a window (`discfw-flasher --help`).

## Build

Needs Rust 1.97 or newer.

```
cargo build --release                         # target/release/discfw-flasher
cargo build --release --no-default-features   # command line only, no window
cargo test                                    # tests
make -C writer test                           # the writer on a simulated NAND
make -C writer install                        # rebuild the writer (Buildroot cross compiler)
omnipackage build --distros debian_13         # Linux package (.omnipackage/, podman or docker)
scripts/make-icons                            # packaging/icon.svg → icon.png, .ico, .icns (inkscape, Pillow)
```

## License

GPL-3.0-or-later. Payloads: `crates/core/payload/README.md`. The flasher uses the same lock file as diskOS and
`disc-flash`, so only one program uses the player at a time.
