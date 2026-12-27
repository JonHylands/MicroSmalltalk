"Blinks the color LED of a TinyS3."!

Object subclass: #Blinker
    instanceVariableNames: 'led'!

!Blinker class methodsFor: 'instance creation'!
new
    ^super new initialize! !

!Blinker methodsFor: 'initialization'!
initialize
    "The LED gets its power from pin 17 and its colors from pin 18."
    (Pin output: 17) high.
    led := NeoPixel pin: 18! !

!Blinker methodsFor: 'running'!
blink
    led red: 0 green: 0 blue: 20.
    Smalltalk wait: 125.
    led off.
    Smalltalk wait: 875!

run
    "Until Ctrl-C. Then change blink, and run again."
    [true] whileTrue: [self blink]! !
