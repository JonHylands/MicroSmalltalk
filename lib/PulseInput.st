PulseInput comment: 'Measures pulses, such as those of an RC receiver. The hardware does that in the background.'!

Object subclass: #PulseInput
    instanceVariableNames: 'pin timeout'!

!PulseInput class methodsFor: 'instance creation'!
pin: aPin
    ^self pin: aPin from: 1 to: 1000000000!

servo: aPin
    "Ignores what cannot come from an RC receiver."
    ^self pin: aPin from: 800 to: 2200!

pin: aPin from: shortest to: longest
    "Pulses of other widths, in microseconds, are ignored."
    ^self new setPin: aPin from: shortest to: longest! !

!PulseInput methodsFor: 'initialization'!
setPin: aPin from: shortest to: longest
    pin := aPin.
    timeout := 100.
    Smalltalk pulsesOn: pin from: shortest to: longest!

timeout: milliseconds
    "After so long without a pulse there is no signal."
    timeout := milliseconds! !

!PulseInput methodsFor: 'reading'!
hasSignal
    ^self width notNil!

width
    "How long the last pulse was high, in microseconds. nil if there is no signal."
    ^Smalltalk pulseAt: pin within: timeout!

period
    "From one pulse to the next, in microseconds. nil if there is no signal."
    ^Smalltalk pulsePeriodAt: pin within: timeout!

frequency
    "Per second. nil if there is no signal."
    | period |
    period := self period.
    ^period ifNotNil: [1000000 / period]!

duty
    "For how much of the time it is high, of 1000. nil if there is no signal."
    | width period |
    width := self width.
    period := self period.
    ^(width isNil or: [period isNil]) ifFalse: [(1000.0 * width / period) rounded]! !
