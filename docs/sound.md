# Sound

`Speaker` and `Sound`, in `sound/`, play tones and short recordings through a chip on I2S, such as the PCM5101 or MAX98357. Only the
ESP32-S3 can do that so far. A device gets them with `uses = sound` (see [Devices and projects](../README.md#devices-and-projects)).

    speaker := Speaker clock: 48 frame: 38 data: 47.        "BCK, LRCK or WS, and DIN"
    beep := Sound tone: 2000 for: 120.
    speaker play: beep , (Sound silence: 60) , beep.

- It plays in the background. `play:` answers at once, and takes the place of what was being played.
- `tone:for:volume:` has the volume in percent; without it, it is 50.
- `Sound samples:` takes a ByteArray with a recording: 16-bit samples of one channel, the low byte first, 16,000 per second. So a second
  takes 32 KB.
- `switchOff` stops the clock of the chip, which saves power.
- Sound takes 8 KB of the memory inside the chip, where WiFi and Bluetooth have theirs too.

It has been tried on the Waveshare ESP32-S3-Touch-LCD-1.46. `make run-sound` tests it on Linux.
