"Blinks the LED of a WeAct STM32F405 Core Board."!

Object subclass: #Blinker
    instanceVariableNames: 'led'!

!Blinker class methodsFor: 'instance creation'!
new
    ^super new initialize! !

!Blinker methodsFor: 'initialization'!
initialize
    led := Pin output: #B2! !

!Blinker methodsFor: 'running'!
blink
    led high.
    Smalltalk wait: 125.
    led low.
    Smalltalk wait: 875!

run
    "Until Ctrl-C. Then change blink, and run again."
    [true] whileTrue: [self blink]! !
