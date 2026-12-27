"Measures the voltage on a pin. More than 3.3 volts will damage the chip."!

Object subclass: #AnalogInput
    instanceVariableNames: 'pin'!

!AnalogInput class methodsFor: 'instance creation'!
pin: aPin
    ^self new setPin: aPin! !

!AnalogInput methodsFor: 'initialization'!
setPin: aPin
    pin := aPin.
    self value! !

!AnalogInput methodsFor: 'reading'!
value
    "0 to 4095"
    ^Smalltalk analogAt: pin!

millivolts
    ^Smalltalk millivoltsAt: pin!

millivoltsOf: count
    "The average of that many readings, to get rid of noise"
    | sum |
    sum := 0.
    count timesRepeat: [sum := sum + self millivolts].
    ^sum // count! !
