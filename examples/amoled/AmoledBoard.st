"The parts of a Waveshare ESP32-S3-Touch-AMOLED-1.8, version 1, whose pins are in boards/WaveshareAmoled18.txt.

Instance variables:
    i2c         The bus with the touch panel, the pin expander, the power chip, the IMU, the clock and the sound.
    expander    The PinExpander, which has the reset lines.
    display     The SH8601.
    touch       The FT3168."!

Object subclass: #AmoledBoard
    instanceVariableNames: 'i2c expander display touch'!

!AmoledBoard class methodsFor: 'instance creation'!
new

    ^super new initialize; yourself.! !

!AmoledBoard methodsFor: 'initialization'!
initialize

    i2c := I2C scl: #scl sda: #sda.
    expander := PinExpander on: i2c.
    touch := FT3168 on: i2c.
    display := SH8601
        on: (SPI
            sck: #lcdClock
            data: #(lcdData0 lcdData1 lcdData2 lcdData3)
            selectPin: #lcdSelect
            frequency: 40000000
            mode: 0)
        width: 368
        height: 448.! !

!AmoledBoard methodsFor: 'accessing'!
i2c

    ^i2c.!

display

    ^display.!

touch

    ^touch.! !

!AmoledBoard methodsFor: 'running'!
start
    "Switch the display on. It shows what was drawn before, so nothing old or random is seen."

    self reset.
    display start.
    touch start.
    display brightness: 70.!

reset
    "The first three lines of the pin expander reset the display and the touch panel, and switch the power of the display."

    0 to: 2 do: [:i | expander pin: i put: 0].
    Smalltalk wait: 20.
    0 to: 2 do: [:i | expander pin: i put: 1].
    Smalltalk wait: 200.! !
