# Displays with colors

The classes in `display/` draw in color, on boards with PSRAM. A device gets them with `uses = display` (see
[Devices and projects](../README.md#devices-and-projects)). Small displays with one color are in `examples/display`.

| Class | For |
| --- | --- |
| `Canvas` | Drawing: areas, lines, circles, arcs, text and pictures, with smooth edges |
| `Fonts` | The letters |
| `SPD2010` | A display with this chip, on four data lines. It is a `Canvas` that can show itself |
| `SPD2010Touch` | The touch panel of the same chip |
| `PinExpander` | A TCA9554 or PCA9554, which has the reset lines on many such boards |

`examples/round` uses them all, on a Waveshare ESP32-S3-Touch-LCD-1.46: a dial that shows the time since the start, and that you can
paint on with a finger. That board needs the [firmware for octal PSRAM](esp32-s3.md):

    ./build/mstc -t -o round.tab examples/round                   # its table, for 0x2F0000
    ./build/mstc -b build/base.img -o round.img examples/round    # the application, for 0x210000

It is the only board this has been tried on.

## Drawing

    display
        fill: 16r000018;
        fillX: 20 y: 20 width: 100 height: 40 color: 16rFF0000;
        lineFromX: 0 y: 0 toX: 411 y: 411 width: 3 color: 16rFFFFFF;
        diskX: 206 y: 206 radius: 50 color: 16r00FF00;
        circleX: 206 y: 206 radius: 80 width: 4 color: 16rFFFF00;
        arcX: 206 y: 206 radius: 200 width: 14 from: 0 sweep: 270 color: 16rFF9000;
        text: 'Hello' centerX: 206 y: 150 font: Fonts large color: 16rFFFFFF;
        show.

- `fillX:y:width:height:from:to:` is a gradient, `roundArcX:...` an arc with round ends, and `triangleX:...` a triangle.
- `jpeg:x:y:` draws a JPEG picture, from a ByteArray with the contents of the file. It has to be a baseline one, not progressive.
- A color is `16rRRGGBB`, or `{16rRRGGBB. 50}` to cover only 50 percent of what is below. The display has 5 bits of red, 6 of green and 5 of blue.
- x 0 and y 0 is the left upper corner, also of a round display. What is outside is left out. Numbers can be Floats.
- Angles are degrees, clockwise from the top.
- Drawing happens in memory. `show` sends all of it, `showX:y:width:height:` only a part, which is faster.
- `draw:x:y:` copies another `Canvas`: for a picture that takes long to draw and does not change, such as the ticks of a dial.
- `Fonts` has `small`, `medium` and `large`, with the characters of ASCII, and `digits`, which has no letters.
  `tools/makefont.py` makes them, also from other fonts and in other sizes.

A picture of 412 x 412 takes 332 KB. On the board above, `show` takes 17 ms, the whole dial 48 ms to draw, and a short line with its
part of the display 6 ms. Nothing else runs during each of these primitives.

## Touch

    touch := SPD2010Touch on: (I2C scl: #scl sda: #sda).
    touch
        whenDown: [:x :y | ...];
        whenMoved: [:x :y | ...];
        whenUp: [:x :y | ...];
        start.

It looks for fingers 50 times a second. The blocks tell of the first finger; `fingers` answers all of them.

## Other displays

A display needs a subclass of `Canvas` with `start` and `show`. `pixels` is a ByteArray with what most of these chips want: two bytes for
each pixel, the high one first. For chips with four data lines (QSPI):

    spi := SPI sck: 40 data: #(46 45 42 41) selectPin: 21 frequency: 80000000 mode: 0.
    spi during: [spi write: #[16r32 0 16r2C 0]; writeQuad: pixels].

`write:` uses the first of the lines and `writeQuad:` all. Only the ESP32-S3 can do that.

## Tests

`make run-canvas` draws small pictures and compares them, checks what is sent to the display and what a made-up touch panel leads to, and
draws 1,500 shapes of any size, anywhere.
