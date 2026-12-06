# Battery life: stock firmware and discfw

discfw uses less battery current than the FiiO stock firmware. To find the causes, the unchanged FiiO V2.57 software ran on the same player. The fuel gauge gave the battery current each second.

The conditions were the same for the 2 firmwares:

- The player was on battery power.
- The screen was off.
- Wi-Fi was off.
- Bluetooth was on, with no connection.
- The player played the same MP3 album.

| State | Stock | discfw |
|---|---|---|
| Stopped or paused, DAC on | 106 mA | 74 mA |
| Stopped or paused, DAC off | 84 mA | 66 mA |
| Playback | 112 mA | 100 mA |

## Why the stock firmware uses more current

1. **The DAC stays on for 5 minutes after playback stops: +22 mA.** The delay is fixed in the code of FiiO's player. While the DAC is on, also during playback, the stock firmware polls the DAC approximately 30 times each second. discfw does not poll the DAC. It powers down the DAC after the time in `dac_off_s` of the power profile ([USAGE.md](USAGE.md#battery-and-power)).
2. **Bluetooth is always discoverable and listens for connections each 160 ms: approximately 8 mA.** With Bluetooth off, the stock firmware used 8 mA less. discfw listens each 1.28 s, which is the Bluetooth default. discfw is discoverable only in Bluetooth receiver mode.
3. **The DAC power supply always stays on: approximately 9 mA, estimated.** The "DAC off" state of the stock firmware is a low-power mode, and the DAC power supply stays on. discfw closes the DAC driver, and the driver then turns off the supply. This is probably the cause of the remaining difference, but there was no separate measurement.
4. **The screen comes on for approximately 60 s each time you connect or disconnect USB: approximately +40 mA during that minute.** discfw turns on the screen only when you push a button.

During playback, the difference is 12 mA. There was no more analysis of this difference. It includes the Bluetooth current and the polls of the DAC.

## What made no difference

Each of these changes had an effect of 3 mA or less on the current of the stock firmware:

- The stock UI program was frozen. This program wakes the CPU approximately 450 times each second.
- The touch controller and the display panel went into sleep mode.
- The display engine was stopped.

In the 2 firmwares, the CPU load is approximately 1 % when the player is idle.

## Not measured

These items were not measured:

- The stock firmware with playback paused.
- The stock firmware with Wi-Fi on.
- The charge protection of the stock firmware.

All the values are from 1 player.
