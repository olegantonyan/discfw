# Battery life: stock vs discfw

discfw draws less current than FiiO's firmware. To find out why, FiiO's V2.57 software ran unchanged on the same player, and the battery current was read from the fuel gauge once a second. Both firmwares: on battery, screen off, Wi-Fi off, Bluetooth on with nothing connected, the same MP3 album.

| State | Stock | discfw |
|---|---|---|
| Stopped or paused, DAC on | 106 mA | 74 mA |
| Stopped or paused, DAC off | 84 mA | 66 mA |
| Playing | 112 mA | 100 mA |

## Why stock draws more

1. **The DAC stays on for 5 minutes after playback stops: +22 mA.** The delay is fixed in FiiO's player. While the DAC is on, stock also queries it about 30 times a second, during playback too. discfw never queries it, and powers it down per power profile (`dac_off_s`, see [USAGE.md](USAGE.md#battery-and-power)).
2. **Bluetooth is always discoverable and listens for connections every 160 ms: about 8 mA.** Turning stock's Bluetooth off saved 8 mA. discfw listens every 1.28 s (the Bluetooth default) and is discoverable only in Bluetooth receiver mode.
3. **The DAC supply is never cut: about 9 mA, estimated.** Stock's "DAC off" is a low-power mode that keeps the DAC's supply on. discfw closes the DAC driver, which switches the supply off. This likely accounts for the remaining gap but was not measured on its own.
4. **The screen lights up for about 60 s on every USB plug or unplug: about +40 mA for that minute.** discfw wakes the screen only on a button press.

The 12 mA gap during playback was not split further; Bluetooth and the DAC queries are part of it.

## What made no difference

Each of these changed stock's current by 3 mA or less:

- freezing stock's UI program, which wakes the CPU about 450 times a second;
- putting the touch controller and the display panel to sleep;
- stopping the display engine.

CPU load is low in both firmwares: about 1 % when idle.

## Not measured

Stock's pause, Wi-Fi on, and stock's charge protection. All numbers come from one player.
