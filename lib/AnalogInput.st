"Measures the voltage on a pin. More than 3.3 volts will damage the chip."!

Object subclass: #AnalogInput
    instanceVariableNames: 'pin'!

!AnalogInput class methodsFor: 'instance creation'!
pin: aPin
    "Answer an input on aPin. Not every pin can do this."

    ^self new initialize: aPin; yourself.! !

!AnalogInput methodsFor: 'initialization'!
initialize: aPin
    "Measure once, to find out now if the pin cannot do that."

    pin := aPin.
    self value.! !

!AnalogInput methodsFor: 'reading'!
value
    "Measure the voltage, and answer it as the chip does: from 0 to 4095."

    ^Smalltalk analogAt: pin.!

millivolts
    "Measure the voltage, and answer it in millivolts."

    ^Smalltalk millivoltsAt: pin.!

millivoltsOf: count
    "Measure the voltage count times, and answer the average in millivolts. This gets rid of
    noise."

    | sum |
    sum := 0.
    count timesRepeat: [sum := sum + self millivolts].
    ^sum // count.! !
