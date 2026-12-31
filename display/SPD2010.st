"A round or square display with the chip SPD2010, which is connected with four data lines (QSPI), such as the one with 412 x 412
pixels of the Waveshare ESP32-S3-Touch-LCD-1.46. It is a Canvas; show sends it to the display:

    display := SPD2010
        on: (SPI sck: 40 data: #(46 45 42 41) selectPin: 21 frequency: 80000000 mode: 0)
        width: 412 height: 412.
    display start; fill: 16r0000FF; show.

Reset it before start, by its reset line. The light behind it is separate.

Instance variables:
    spi     An SPI with four data lines.
    turn    A Semaphore that lets one process at a time show something."!

Canvas subclass: #SPD2010
    instanceVariableNames: 'spi turn'!

!SPD2010 class methodsFor: 'instance creation'!
on: anSPI width: columns height: lines

    ^(self width: columns height: lines) spi: anSPI; yourself.! !

!SPD2010 class methodsFor: 'constants'!
setup
    "Answer what the chip has to be told about its panel: a command, how many bytes follow, and those bytes, again and
    again. This is from Espressif's driver esp_lcd_spd2010 2.0.0, Copyright 2023 Espressif Systems, Apache License 2.0."

    ^#[255 3 32 16 16 12 1 17 16 1 2 17 1 17 21 1 66 22 1 17 26 1 2 27 1 17 97 1 128 98 1 128 84 1 68 88 1 136 92 1
        204 255 3 32 16 16 32 1 128 33 1 129 34 1 49 35 1 32 36 1 17 37 1 17 38 1 18 39 1 18 48 1 128 49 1 129 50 1
        49 51 1 32 52 1 17 53 1 17 54 1 18 55 1 18 255 3 32 16 16 65 1 17 66 1 34 67 1 51 73 1 17 74 1 34 75 1 51 255
        3 32 16 21 0 1 0 1 1 0 2 1 0 3 1 0 4 1 16 5 1 12 6 1 35 7 1 34 8 1 33 9 1 32 10 1 51 11 1 50 12 1 52 13 1 53
        14 1 1 15 1 1 32 1 0 33 1 0 34 1 0 35 1 0 36 1 12 37 1 16 38 1 32 39 1 33 40 1 34 41 1 35 42 1 51 43 1 50 44
        1 52 45 1 53 46 1 1 47 1 1 255 3 32 16 22 0 1 0 1 1 0 2 1 0 3 1 0 4 1 8 5 1 4 6 1 25 7 1 24 8 1 23 9 1 22 10
        1 51 11 1 50 12 1 52 13 1 53 14 1 1 15 1 1 32 1 0 33 1 0 34 1 0 35 1 0 36 1 4 37 1 8 38 1 22 39 1 23 40 1 24
        41 1 25 42 1 51 43 1 50 44 1 52 45 1 53 46 1 1 47 1 1 255 3 32 16 18 0 1 153 42 1 40 43 1 15 44 1 22 45 1 40
        46 1 15 255 3 32 16 160 8 1 220 255 3 32 16 69 1 1 156 3 1 156 255 3 32 16 66 5 1 44 255 3 32 16 17 80 1 1 255
        3 32 16 0 42 4 0 0 1 155 43 4 0 0 1 155 255 3 32 16 64 134 1 0 255 3 32 16 0 255 3 32 16 18 13 1 102 255 3 32
        16 23 57 1 60 255 3 32 16 49 56 1 3 57 1 240 54 1 3 55 1 232 52 1 3 53 1 207 50 1 3 51 1 186 48 1 3 49 1 162
        46 1 3 47 1 149 44 1 3 45 1 126 42 1 3 43 1 98 40 1 3 41 1 68 38 1 2 39 1 252 36 1 2 37 1 208 34 1 2 35 1 152
        32 1 2 33 1 111 30 1 2 31 1 50 28 1 1 29 1 246 26 1 1 27 1 184 24 1 1 25 1 110 22 1 1 23 1 65 20 1 0 21 1 253
        18 1 0 19 1 207 16 1 0 17 1 152 14 1 0 15 1 137 12 1 0 13 1 121 10 1 0 11 1 103 8 1 0 9 1 85 6 1 0 7 1 63 4
        1 0 5 1 40 2 1 0 3 1 14 255 3 32 16 0 255 3 32 16 50 56 1 3 57 1 240 54 1 3 55 1 232 52 1 3 53 1 207 50 1 3
        51 1 186 48 1 3 49 1 162 46 1 3 47 1 149 44 1 3 45 1 126 42 1 3 43 1 98 40 1 3 41 1 68 38 1 2 39 1 252 36 1
        2 37 1 208 34 1 2 35 1 152 32 1 2 33 1 111 30 1 2 31 1 50 28 1 1 29 1 246 26 1 1 27 1 184 24 1 1 25 1 110 22
        1 1 23 1 65 20 1 0 21 1 253 18 1 0 19 1 207 16 1 0 17 1 152 14 1 0 15 1 137 12 1 0 13 1 121 10 1 0 11 1 103
        8 1 0 9 1 85 6 1 0 7 1 63 4 1 0 5 1 40 2 1 0 3 1 14 255 3 32 16 0 255 3 32 16 17 96 1 1 101 1 3 102 1 56 103
        1 4 104 1 52 105 1 3 97 1 3 98 1 56 99 1 4 100 1 52 10 1 17 11 1 32 12 1 32 85 1 6 255 3 32 16 66 5 1 61 6 1
        3 255 3 32 16 0 255 3 32 16 18 31 1 220 255 3 32 16 23 17 1 170 22 1 18 11 1 195 16 1 14 20 1 170 24 1 160 26
        1 128 31 1 128 255 3 32 16 17 48 1 238 255 3 32 16 18 21 1 15 255 3 32 16 45 1 1 62 255 3 32 16 64 131 1 196
        255 3 32 16 18 0 1 204 54 1 160 42 1 45 43 1 30 44 1 38 45 1 45 46 1 30 31 1 230 255 3 32 16 160 8 1 230 255
        3 32 16 18 16 1 15 255 3 32 16 24 1 1 1 0 1 30 255 3 32 16 67 3 1 4 255 3 32 16 24 58 1 1 255 3 32 16 80 5 1
        8 255 3 32 16 0 255 3 32 16 80 0 1 166 1 1 166 255 3 32 16 0 255 3 32 16 80 8 1 85 255 3 32 16 0 255 3 32 16
        16 11 1 67 12 1 18 16 1 1 17 1 18 21 1 0 22 1 0 26 1 0 27 1 0 97 1 0 98 1 0 81 1 17 85 1 85 88 1 0 92 1 0 255
        3 32 16 16 32 1 129 33 1 130 34 1 114 48 1 0 49 1 0 50 1 0 255 3 32 16 16 68 1 68 69 1 85 70 1 102 71 1 119
        73 1 0 74 1 0 75 1 0 255 3 32 16 23 55 1 0 255 3 32 16 21 4 1 8 5 1 4 6 1 28 7 1 26 8 1 24 9 1 22 36 1 5 37
        1 9 38 1 23 39 1 25 40 1 27 41 1 29 255 3 32 16 22 4 1 9 5 1 5 6 1 29 7 1 27 8 1 25 9 1 23 36 1 4 37 1 8 38
        1 22 39 1 24 40 1 26 41 1 28 255 3 32 16 24 31 1 2 255 3 32 16 17 21 1 153 22 1 153 28 1 136 29 1 136 30 1 136
        19 1 240 20 1 52 255 3 32 16 18 18 1 137 6 1 6 24 1 0 255 3 32 16 17 10 1 0 11 1 240 12 1 240 106 1 16 255 3
        32 16 0 255 3 32 16 17 8 1 112 9 1 0 255 3 32 16 0 53 1 0 255 3 32 16 18 33 1 112 255 3 32 16 45 2 1 0 255 3
        32 16 0].! !

!SPD2010 methodsFor: 'initialization'!
spi: anSPI

    spi := anSPI.
    turn := Semaphore forMutualExclusion.! !

!SPD2010 methodsFor: 'running'!
start
    "Set up the chip, show what is drawn so far, and switch the display on."

    | setup index count |
    self
        command: 16rFF with: #[16r20 16r10 0]; "the usual commands"
        command: 16r36 with: #[0]; "the right way up; red comes first"
        command: 16r3A with: #[16r55]. "16 bits for each pixel"
    setup := self class setup.
    index := 1.
    [index < setup size] whileTrue: [
        count := setup at: index + 1.
        self command: (setup at: index) with: (setup copyFrom: index + 2 to: index + 1 + count).
        index := index + 2 + count].
    self command: 16r11 with: #[]. "wake up, which takes a moment"
    Smalltalk wait: 120.
    self
        show;
        isOn: true.!

isOn: aBoolean
    "Switch the picture on or off. The display keeps it."

    self command: (aBoolean ifTrue: [16r29] ifFalse: [16r28]) with: #[].! !

!SPD2010 methodsFor: 'showing'!
show
    "Send all that is drawn to the display."

    self showY: 0 height: self height.!

showY: top height: lines
    "Send only some of the lines, which is faster."

    self showX: 0 y: top width: self width height: lines.!

showX: left y: top width: columns height: lines
    "Send only a part. The chip wants columns in groups of 4, so it can be a little more."

    | first last from to |
    first := (left max: 0) // 4 * 4.
    last := ((left + columns + 3) // 4 * 4 min: self width) - 1.
    from := top max: 0.
    to := (top + lines min: self height) - 1.
    (first > last or: [from > to]) ifTrue: [^self].
    turn critical: [
        self
            command: 16r2A with: (self bytesFrom: first to: last);
            command: 16r2B with: (self bytesFrom: from to: to);
            sendColumns: first to: last lines: from to: to].!

sendColumns: first to: last lines: from to: to
    "Send the pixels. The first byte says that they come on four lines, and 16r2C is the command."

    | row pixels |
    row := self width * 2.
    pixels := self pixels.
    spi during: [
        spi write: #[16r32 0 16r2C 0].
        (first = 0 and: [last = (self width - 1)])
            ifTrue: [spi writeQuad: pixels from: from * row + 1 to: to + 1 * row]
            ifFalse: [from to: to do: [:y | spi writeQuad: pixels from: y * row + (first * 2) + 1 to: y * row + (last * 2) + 2]]].!

command: number with: bytes
    "Send a command. It goes over one line, as the first byte says."

    | start |
    start := ByteArray new: 4.
    start at: 1 put: 2; at: 3 put: number.
    spi write: start , bytes.!

bytesFrom: first to: last
    "Answer two numbers as the chip wants them, in two bytes each."

    ^(ByteArray new: 4)
        unsignedShortAt: 1 put: first bigEndian: true;
        unsignedShortAt: 3 put: last bigEndian: true;
        yourself.! !
