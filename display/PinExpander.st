"A TCA9554 or PCA9554: eight more pins, on an I2C bus. They are numbered from 0 to 7, though some boards, such as those of
Waveshare, count from 1.

    more := PinExpander on: (I2C scl: 10 sda: 11).
    more pin: 0 put: 1.
    more isHigh: 4.

All are inputs until something is put there.

Instance variables:
    i2c        The bus.
    address    Its address there, from 16r20 to 16r27, or from 16r38 for a TCA9554A.
    levels     A bit for each pin that is an output: whether it is high.
    inputs     A bit for each pin that is an input."!

Object subclass: #PinExpander
    instanceVariableNames: 'i2c address levels inputs'!

!PinExpander class methodsFor: 'instance creation'!
on: anI2C
    "Answer one at the first address, 16r20."

    ^self on: anI2C address: 16r20.!

on: anI2C address: anInteger

    ^self new initialize: anI2C address: anInteger; yourself.! !

!PinExpander methodsFor: 'initialization'!
initialize: anI2C address: anInteger
    "Go on with what the chip does already, since it is not reset together with the board."

    i2c := anI2C.
    address := anInteger.
    levels := i2c byteFrom: address register: 1.
    inputs := i2c byteFrom: address register: 3.! !

!PinExpander methodsFor: 'pins'!
pin: number put: level
    "Make a pin an output that is high, 1, or low, 0."

    | bit |
    bit := 1 bitShift: number.
    levels := (levels bitOr: bit) - (level = 0 ifTrue: [bit] ifFalse: [0]).
    i2c byte: levels to: address register: 1.
    (inputs bitAnd: bit) = 0 ifTrue: [^self].
    inputs := inputs - bit.
    i2c byte: inputs to: address register: 3.!

isHigh: number
    "Answer whether a pin is high now."

    ^((i2c byteFrom: address register: 0) bitAnd: (1 bitShift: number)) > 0.! !
