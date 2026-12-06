# Battery life: stock vs discfw

discfw draws less battery current than FiiO's firmware. To find the causes, FiiO's V2.57 software ran unchanged on the same player, and the battery current was read from the fuel gauge once a second. Conditions for both firmwares: on battery, screen off, Wi-Fi off, Bluetooth on with no device connected, the same MP3 album.

| State | Stock | discfw |
|---|---|---|
| Stopped or paused, DAC on | 106 mA | 74 mA |
| Stopped or paused, DAC off | 84 mA | 66 mA |
| Playing | 112 mA | 100 mA |

## Why stock draws more

1. **The DAC stays on for 5 minutes after playback stops: +22 mA.** The delay is hard-coded in FiiO's player. While the DAC is on, also during playback, stock polls it about 30 times a second. discfw never polls the DAC and powers it down after the power profile's `dac_off_s` ([USAGE.md](USAGE.md#battery-and-power)).
2. **Bluetooth is always discoverable and listens for connections every 160 ms: about 8 mA.** Turning Bluetooth off on stock saved 8 mA. discfw listens every 1.28 s (the Bluetooth default) and is discoverable only in Bluetooth receiver mode.
3. **The DAC supply is never cut: about 9 mA, estimated.** Stock's "DAC off" is a low-power mode with the DAC supply still on. discfw closes the DAC driver, which switches the supply off. This likely explains the rest of the gap, but it was not measured separately.
4. **The screen turns on for about 60 s on every USB plug or unplug: about +40 mA during that minute.** discfw turns the screen on only on a button press.

The 12 mA gap during playback was not broken down further; it includes Bluetooth and the DAC polling.

## What made no difference

Each of these changed stock's current by 3 mA or less:

- freezing stock's UI program, which wakes the CPU about 450 times a second;
- putting the touch controller and the display panel to sleep;
- stopping the display engine.

CPU load is about 1 % when idle in both firmwares.

## Not measured

Stock while paused, stock with Wi-Fi on, stock's charge protection. All numbers are from one player.
