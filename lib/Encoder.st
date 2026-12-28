"A quadrature encoder, which tells how far something has turned and in which direction. It has two
signals, a and b. The hardware counts every edge of both in the background, so none are missed.

Instance variables:
    pin    The pin of signal a. The hardware knows the encoder by this one."!

Object subclass: #Encoder
    instanceVariableNames: 'pin'!

!Encoder class methodsFor: 'instance creation'!
a: aPin b: anotherPin
    "Answer an encoder on these pins, and begin to count at 0. Exchange the pins to count the other
    way."

    ^self new initialize: aPin b: anotherPin; yourself.! !

!Encoder methodsFor: 'initialization'!
initialize: aPin b: anotherPin
    "Have the hardware begin to count. It knows the encoder by its first pin."

    pin := aPin.
    Smalltalk encoderOn: aPin and: anotherPin.! !

!Encoder methodsFor: 'accessing'!
value
    "Answer the count: up in one direction, and down in the other. Each line of the encoder counts
    four times. After 1073741823 comes -1073741824."

    ^Smalltalk encoderAt: pin.!

value: anInteger
    "Go on counting from anInteger."

    Smalltalk encoderAt: pin put: anInteger.!

reset
    "Go on counting from 0."

    self value: 0.! !
