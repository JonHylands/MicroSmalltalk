"A digital input or output.

Instance variables:
    number    A GPIO number, the chip's name for the pin, such as #B2, or a name from the table of
              the board, such as #led."!

Object subclass: #Pin
    instanceVariableNames: 'number'!

!Pin class methodsFor: 'instance creation'!
output: aPin
    "Answer a pin that is driven high or low from here."

    ^self new initialize: aPin mode: 3; yourself.!

input: aPin
    "Answer a pin to read. With nothing connected, what it reads is random."

    ^self new initialize: aPin mode: 0; yourself.!

inputPullUp: aPin
    "Answer a pin that reads high unless something pulls it low, such as a button to ground."

    ^self new initialize: aPin mode: 1; yourself.!

inputPullDown: aPin
    "Answer a pin that reads low unless something pulls it high."

    ^self new initialize: aPin mode: 2; yourself.! !

!Pin methodsFor: 'initialization'!
initialize: aPin mode: mode
    "Set up the hardware. The mode is a number of the firmware's HalPinMode."

    number := aPin.
    Smalltalk pin: number mode: mode.! !

!Pin methodsFor: 'accessing'!
number
    "Answer the number or name that this pin was made with."

    ^number.! !

!Pin methodsFor: 'output'!
high
    "Drive the pin to 3.3 volts."

    self value: true.!

low
    "Drive the pin to ground."

    self value: false.!

value: aBoolean
    "Drive the pin high for true, and low for false. It has to be an output."

    Smalltalk pin: number put: aBoolean.!

toggle
    "Drive the pin low if it is high, and high if it is low."

    self value: self isHigh not.! !

!Pin methodsFor: 'input'!
isHigh
    "Answer whether there is a high level on the pin now. An output can be read too."

    ^Smalltalk pinAt: number.!

isLow
    "Answer whether there is a low level on the pin now."

    ^self isHigh not.! !
