class: Blinker
superclass: Object
variables: led

"Blinks the color LED of a TinyS3."

class >> new
    ^super new initialize

initialize
    "The LED gets its power from pin 17 and its colors from pin 18."
    (Pin output: 17) high.
    led := NeoPixel pin: 18

blink
    led red: 0 green: 2 blue: 20.
    Smalltalk wait: 125.
    led off.
    Smalltalk wait: 125

run
    "Until Ctrl-C. Then change blink, and run again."
    [true] whileTrue: [self blink]
