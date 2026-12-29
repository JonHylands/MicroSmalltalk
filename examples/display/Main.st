"A display of 128 x 32 on SCL B6 and SDA B7 of an STM32F405, which shows how long the board has run."!

Object subclass: #Main
    instanceVariableNames: ''!

Smalltalk at: #Screen put: nil!

!Main class methodsFor: 'startup'!
start
    "Also finds it if it is connected later."

    Screen := Display on: (I2C scl: #B6 sda: #B7) width: 128 height: 32.
    [Screen start] on: DeviceError do: [:e | Smalltalk wait: 1000. e retry].
    Timer every: 1 second do: [self showTime].!

showTime

    Screen
        clear;
        text: 'MicroSmalltalk' x: 0 y: 0;
        text: (Smalltalk milliseconds // 1000) printString , ' s' x: 0 y: 12 size: 2;
        show.! !
