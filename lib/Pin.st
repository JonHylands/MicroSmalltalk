"A digital input or output, by GPIO number."!

Object subclass: #Pin
    instanceVariableNames: 'number'!

!Pin class methodsFor: 'instance creation'!
output: aNumber
    ^self new setNumber: aNumber mode: 3!

input: aNumber
    ^self new setNumber: aNumber mode: 0!

inputPullUp: aNumber
    "Reads high unless something pulls it low, such as a button to ground."
    ^self new setNumber: aNumber mode: 1!

inputPullDown: aNumber
    ^self new setNumber: aNumber mode: 2! !

!Pin methodsFor: 'initialization'!
setNumber: aNumber mode: mode
    number := aNumber.
    Smalltalk pin: number mode: mode! !

!Pin methodsFor: 'accessing'!
number
    ^number! !

!Pin methodsFor: 'output'!
high
    Smalltalk pin: number put: true!

low
    Smalltalk pin: number put: false!

value: aBoolean
    Smalltalk pin: number put: aBoolean!

toggle
    self value: self isHigh not! !

!Pin methodsFor: 'input'!
isHigh
    ^Smalltalk pinAt: number!

isLow
    ^self isHigh not! !
