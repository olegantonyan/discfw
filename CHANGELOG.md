## [1.0.1] - nightly

### Added

- Option to lock the buttons (off by default). When the screen is locked, the Play button and the volume buttons do not operate. The Power button continues to operate.
- Crossfade: Settings → Playback → Crossfade (0 to 12 s, off by default). An option to skip crossfade on the next track of the same album (off by default).
- Firmware update over Wi-Fi: Settings → About → Version. Select the Stable or Nightly channel, then check for updates. The player downloads the new version, restarts, writes it and restarts again. If the new version does not start, the player goes back to the old one. During the installation, the screen shows the progress as a disc: each part of the disc is a part of the firmware, and the parts that changed show in the accent color. The screen stays on.

### Fixed

### Misc

- Forks: the build option `BR2_DISCFW_REPO` sets the GitHub repository for the About page, the update check and the flasher app. Updates over Wi-Fi can be turned off at build time (`BR2_PACKAGE_DISCFW_OTA`).
- `discreset`, `reboot` and `poweroff` wait while a firmware write is in progress.

## [1.0.0] - 8.12.2026

First stable release.

### Added

- Music playback with MPD: gapless, ReplayGain, 5 play orders, resume after power-on
- Folders, library (search, artists, albums, songs, genres, composers, years, recently added, hi-res), playlists and a queue
- Touch UI: lock screen, quick controls, 4 cover styles, 9 accent colors, button settings
- Equalizer: AutoEQ presets, 10-band graphic and parametric, a preset for each output, jack and set of headphones
- Outputs: 3.5 mm and 4.4 mm jacks, S/PDIF, external USB DAC with its own volume, EQ preset and buttons
- Bluetooth headphones: SBC up to XQ+, AAC, aptX, aptX HD, LDAC, absolute volume
- Modes: USB storage, USB DAC, Bluetooth receiver, AirPlay 2 receiver, RTP receiver
- CUE sheets, lyrics from the microSD card
- Wi-Fi with SSH, SFTP, MPD over the network and mDNS
- Battery: power profiles, charge limit, low-battery and idle power-off, sleep timer
- `discfw-flasher` for Linux, macOS and Windows: install, update, back to stock
