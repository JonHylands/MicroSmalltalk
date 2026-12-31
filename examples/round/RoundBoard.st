"The parts of a Waveshare ESP32-S3-Touch-LCD-1.46, whose pins are in boards/WaveshareRound146.txt.

Instance variables:
    i2c         The bus with the touch panel, the pin expander, the IMU and the clock.
    expander    The PinExpander, which has the reset lines.
    display     The SPD2010.
    touch       The SPD2010Touch.
    light       A PWM for the light behind the display."!

Object subclass: #RoundBoard
    instanceVariableNames: 'i2c expander display touch light'!

!RoundBoard class methodsFor: 'instance creation'!
new

    ^super new initialize; yourself.! !

!RoundBoard methodsFor: 'initialization'!
initialize

    i2c := I2C scl: #scl sda: #sda.
    expander := PinExpander on: i2c.
    touch := SPD2010Touch on: i2c.
    light := PWM pin: #lcdLight frequency: 5000.
    display := SPD2010
        on: (SPI
            sck: #lcdClock
            data: #(lcdData0 lcdData1 lcdData2 lcdData3)
            selectPin: #lcdSelect
            frequency: 80000000
            mode: 0)
        width: 412
        height: 412.! !

!RoundBoard methodsFor: 'accessing'!
i2c

    ^i2c.!

display

    ^display.!

touch

    ^touch.!

brightness: percent
    "0 switches the light off."

    light duty: percent * 10.! !

!RoundBoard methodsFor: 'running'!
start
    "Switch the display on. It shows what was drawn before, so nothing old or random is seen."

    self
        brightness: 0;
        reset: #expanderLcdReset;
        reset: #expanderTouchReset.
    display start.
    touch start.
    self brightness: 70.!

reset: aName
    "Reset a chip, by the line of the pin expander that has this name in the table of the board."

    | line |
    line := Board at: aName.
    expander pin: line put: 0.
    Smalltalk wait: 100.
    expander pin: line put: 1.
    Smalltalk wait: 120.! !
