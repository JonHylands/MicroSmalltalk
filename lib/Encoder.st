Encoder comment: 'A quadrature encoder. The hardware counts every edge of its two signals.'!

Object subclass: #Encoder
    instanceVariableNames: 'pin'!

!Encoder class methodsFor: 'instance creation'!
a: aPin b: anotherPin
    "Starts at 0. Exchange the pins to count the other way."
    ^self new setA: aPin b: anotherPin! !

!Encoder methodsFor: 'initialization'!
setA: aPin b: anotherPin
    pin := aPin.
    Smalltalk encoderOn: aPin and: anotherPin! !

!Encoder methodsFor: 'accessing'!
value
    "Four for each line of the encoder. After 1073741823 comes -1073741824."
    ^Smalltalk encoderAt: pin!

value: anInteger
    Smalltalk encoderAt: pin put: anInteger!

reset
    self value: 0! !
