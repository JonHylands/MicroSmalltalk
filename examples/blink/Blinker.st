"Blinks the light of any board that has a table (see boards)."!

Object subclass: #Blinker
    instanceVariableNames: 'led'!

!Blinker class methodsFor: 'instance creation'!
new
    ^super new initialize! !

!Blinker methodsFor: 'initialization'!
initialize
    led := Led new! !

!Blinker methodsFor: 'running'!
blink
    led on.
    Smalltalk wait: 125.
    led off.
    Smalltalk wait: 875!

run
    "Until Ctrl-C. Then change blink, and run again."
    [true] whileTrue: [self blink]! !
