"A small OLED display on an I2C bus, with an SSD1306 or an SH1106. Most of those of 0.91 inch have 128 x 32
pixels, and those of 0.96 or 1.3 inch 128 x 64:

    d := Display on: (I2C scl: #B6 sda: #B7) width: 128 height: 32.
    d start; text: 'Hello' x: 0 y: 0; show.

All drawing is done in memory, and show sends it, which takes about 13 ms for 32 lines. The left upper corner is
x 0 and y 0. What is outside of the display is left out.

Instance variables:
    i2c             The bus.
    address         Its address there: 16r3C, or 16r3D for some.
    width           In pixels.
    height          The same, 32 or 64.
    firstColumn     Where the memory of the chip begins to be visible: 0, or 2 for an SH1106.
    pixels          A ByteArray with a bit for each pixel. A byte is a column of 8, with the lowest bit on
                    top; the first width bytes are the uppermost 8 lines."!

Object subclass: #Display
    instanceVariableNames: 'i2c address width height firstColumn pixels'!

!Display class methodsFor: 'instance creation'!
on: anI2C width: columns height: lines
    "Answer a display at the usual address. Say start before anything is shown."

    ^self on: anI2C address: 16r3C width: columns height: lines.!

on: anI2C address: anInteger width: columns height: lines

    ^self new initialize: anI2C address: anInteger width: columns height: lines; yourself.! !

!Display class methodsFor: 'constants'!
font
    "Answer 5 bytes for each character from the space to the tilde. Each is a column of 8 pixels."

    ^#[0 0 0 0 0 0 0 95 0 0 0 7 0 7 0 20 127 20 127 20
        36 42 127 42 18 35 19 8 100 98 54 73 86 32 80 0 8 7 3 0
        0 28 34 65 0 0 65 34 28 0 42 28 127 28 42 8 8 62 8 8
        0 128 112 48 0 8 8 8 8 8 0 0 96 96 0 32 16 8 4 2
        62 81 73 69 62 0 66 127 64 0 114 73 73 73 70 33 65 73 77 51
        24 20 18 127 16 39 69 69 69 57 60 74 73 73 49 65 33 17 9 7
        54 73 73 73 54 70 73 73 41 30 0 0 20 0 0 0 64 52 0 0
        0 8 20 34 65 20 20 20 20 20 0 65 34 20 8 2 1 89 9 6
        62 65 93 89 78 124 18 17 18 124 127 73 73 73 54 62 65 65 65 34
        127 65 65 65 62 127 73 73 73 65 127 9 9 9 1 62 65 65 81 115
        127 8 8 8 127 0 65 127 65 0 32 64 65 63 1 127 8 20 34 65
        127 64 64 64 64 127 2 28 2 127 127 4 8 16 127 62 65 65 65 62
        127 9 9 9 6 62 65 81 33 94 127 9 25 41 70 38 73 73 73 50
        3 1 127 1 3 63 64 64 64 63 31 32 64 32 31 63 64 56 64 63
        99 20 8 20 99 3 4 120 4 3 97 89 73 77 67 0 127 65 65 65
        2 4 8 16 32 0 65 65 65 127 4 2 1 2 4 64 64 64 64 64
        0 3 7 8 0 32 84 84 120 64 127 40 68 68 56 56 68 68 68 40
        56 68 68 40 127 56 84 84 84 24 0 8 126 9 2 24 164 164 156 120
        127 8 4 4 120 0 68 125 64 0 32 64 64 61 0 127 16 40 68 0
        0 65 127 64 0 124 4 120 4 120 124 8 4 4 120 56 68 68 68 56
        252 24 36 36 24 24 36 36 24 252 124 8 4 4 8 72 84 84 84 36
        4 4 63 68 36 60 64 64 32 124 28 32 64 32 28 60 64 48 64 60
        68 40 16 40 68 76 144 144 144 124 68 100 84 76 68 0 8 54 65 0
        0 0 119 0 0 0 65 54 8 0 2 1 2 4 2].! !

!Display methodsFor: 'initialization'!
initialize: anI2C address: anInteger width: columns height: lines

    i2c := anI2C.
    address := anInteger.
    width := columns.
    height := lines.
    firstColumn := 0.
    self clear.!

useSH1106
    "The display has this chip. An SSD1306 would show everything 2 pixels too far to the right, and an SH1106
    without this shows it too far to the left, with noise at the edge."

    firstColumn := 2.! !

!Display methodsFor: 'running'!
start
    "Set up the chip, show what is drawn so far, and switch the display on."

    self
        commands: #[16rAE 16rD5 16r80 16rA8] , (ByteArray with: height - 1); "off; clock; number of lines"
        commands: #[16rD3 0 16r40 16r8D 16r14 16r20 2]; "no offset; make the voltage; one page at a time"
        commands: #[16rA1 16rC8 16rDA] , (ByteArray with: (height = 32 ifTrue: [2] ifFalse: [16r12])); "the right way up; wiring"
        commands: #[16rD9 16rF1 16rDB 16r40 16rA4 16rA6]; "timing of the pixels; show the memory, not inverted"
        contrast: 127;
        show;
        isOn: true.!

isOn: aBoolean
    "Switch the display on, or off to save power. It keeps what it shows."

    self commands: (ByteArray with: (aBoolean ifTrue: [16rAF] ifFalse: [16rAE])).!

isInverted: aBoolean
    "Show dark on light."

    self commands: (ByteArray with: (aBoolean ifTrue: [16rA7] ifFalse: [16rA6])).!

contrast: anInteger
    "Set how bright it is, from 0 to 255."

    self commands: #[16r81] , (ByteArray with: anInteger).!

show
    "Send all that is drawn to the display."

    0 to: height // 8 - 1 do: [:page |
        self commands: (ByteArray with: 16rB0 + page)
            , (ByteArray with: firstColumn)
            , #[16r10].
        i2c
            write: (pixels copyFrom: page * width + 1 to: page + 1 * width)
            to: address
            register: 16r40].!

commands: bytes

    i2c write: bytes to: address register: 0.! !

!Display methodsFor: 'accessing'!
width

    ^width.!

height

    ^height.! !

!Display methodsFor: 'drawing'!
clear
    "Make everything dark."

    pixels := ByteArray new: width * height // 8.!

x: x y: y isLit: aBoolean
    "Set one pixel."

    | index bit |
    (self hasX: x y: y) ifFalse: [^self].
    index := y // 8 * width + x + 1.
    bit := 1 bitShift: y \\ 8.
    pixels at: index put: (aBoolean
        ifTrue: [(pixels at: index) bitOr: bit]
        ifFalse: [(pixels at: index) bitAnd: 255 - bit]).!

isLitX: x y: y
    "Answer whether this pixel is lit."

    ^(self hasX: x y: y) and: [
        ((pixels at: y // 8 * width + x + 1) bitAnd: (1 bitShift: y \\ 8)) > 0].!

lineFromX: x1 y: y1 toX: x2 y: y2
    "Draw a line, both ends included."

    | dx dy steps |
    dx := x2 - x1.
    dy := y2 - y1.
    steps := (dx abs max: dy abs) max: 1.
    0 to: steps do: [:i |
        self
            x: x1 + (2 * dx * i + steps // (2 * steps))
            y: y1 + (2 * dy * i + steps // (2 * steps))
            isLit: true].!

frameX: x y: y width: columns height: lines
    "Draw the edge of a rectangle."

    | right bottom |
    right := x + columns - 1.
    bottom := y + lines - 1.
    self
        lineFromX: x y: y toX: right y: y;
        lineFromX: x y: bottom toX: right y: bottom;
        lineFromX: x y: y toX: x y: bottom;
        lineFromX: right y: y toX: right y: bottom.!

fillX: x y: y width: columns height: lines isLit: aBoolean
    "Light a rectangle, or make it dark."

    | bits top count |
    bits := aBoolean ifTrue: [255] ifFalse: [0].
    top := y.
    [top < (y + lines)] whileTrue: [
        count := 8 - (top \\ 8) min: y + lines - top.
        x to: x + columns - 1 do: [:column | self x: column y: top bits: bits count: count].
        top := top + count].!

bitmap: bytes width: columns x: x y: y
    "Draw a picture over what is there. Its bytes are as in pixels: rows of columns bytes, each a column of
    8 pixels."

    0 to: bytes size - 1 do: [:i |
        self x: x + (i \\ columns) y: y + (i // columns * 8) bits: (bytes at: i + 1) count: 8].! !

!Display methodsFor: 'text'!
text: aString x: x y: y
    "Write in letters of 6 by 8 pixels, the space between them included, over what is there. Characters that the
    font does not have become a question mark."

    self text: aString x: x y: y size: 1.!

text: aString x: x y: y size: scale
    "The same with letters that are so many times larger."

    | left |
    left := x.
    aString do: [:character |
        self character: character x: left y: y size: scale.
        left := left + (6 * scale)].!

character: character x: x y: y size: scale

    | code font bits |
    code := character value.
    (code between: 32 and: 126) ifFalse: [code := 63].
    font := self class font.
    0 to: 5 do: [:column |
        bits := column = 5 ifTrue: [0] ifFalse: [font at: code - 32 * 5 + column + 1].
        scale = 1
            ifTrue: [self x: x + column y: y bits: bits count: 8]
            ifFalse: [self x: column * scale + x y: y bits: bits size: scale]].! !

!Display methodsFor: 'private'!
hasX: x y: y

    ^x >= 0 and: [x < width and: [y >= 0 and: [y < height]]].!

x: x y: y bits: bits count: count
    "Set count pixels below each other, up to 8, to the lowest bits. They may be in two bytes of pixels."

    | shift mask index |
    (x < 0 or: [x >= width]) ifTrue: [^self].
    shift := y \\ 8.
    mask := (1 bitShift: count) - 1.
    index := y // 8 * width + x + 1.
    self at: index put: (bits bitShift: shift) mask: (mask bitShift: shift).
    shift + count > 8 ifTrue: [
        self at: index + width put: (bits bitShift: shift - 8) mask: (mask bitShift: shift - 8)].!

at: index put: bits mask: mask
    "Change only the pixels of this byte that are in the mask. Above and below the display there are none."

    | lit |
    (index between: 1 and: pixels size) ifFalse: [^self].
    lit := mask bitAnd: 255.
    pixels at: index put: (((pixels at: index) bitAnd: 255 - lit) bitOr: (bits bitAnd: lit)).!

x: x y: y bits: bits size: scale
    "Draw a column of 8 pixels, each as a square of scale by scale."

    0 to: 7 do: [:i |
        self
            fillX: x
            y: i * scale + y
            width: scale
            height: scale
            isLit: ((bits bitShift: 0 - i) bitAnd: 1) = 1].! !
