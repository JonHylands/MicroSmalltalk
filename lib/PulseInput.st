"Measures the pulses that arrive at a pin, such as those of an RC receiver: how long it is high,
and how often. The hardware does that in the background, to a microsecond.

Instance variables:
    pin        The number or name of the pin.
    timeout    After how many milliseconds without a pulse there is no signal any more."!

Object subclass: #PulseInput
    instanceVariableNames: 'pin timeout'!

!PulseInput class methodsFor: 'instance creation'!
pin: aPin
    "Answer an input for pulses of any width."

    ^self pin: aPin from: 1 to: 1000000000.!

servo: aPin
    "Answer an input for one channel of an RC receiver. It ignores pulses that cannot come from
    one."

    ^self pin: aPin from: 800 to: 2200.!

pin: aPin from: shortest to: longest
    "Answer an input that ignores pulses of other widths, in microseconds."

    ^self new initialize: aPin from: shortest to: longest; yourself.! !

!PulseInput methodsFor: 'initialization'!
initialize: aPin from: shortest to: longest
    "Have the hardware begin to measure."

    pin := aPin.
    timeout := 100 ms.
    Smalltalk pulsesOn: pin from: shortest to: longest.!

timeout: milliseconds
    "Set after how long without a pulse there is no signal any more. It is 100 ms at first."

    timeout := milliseconds.! !

!PulseInput methodsFor: 'reading'!
hasSignal
    "Answer whether pulses arrive."

    ^self width notNil.!

width
    "Answer how long the last pulse was high, in microseconds, or nil if there is no signal."

    ^Smalltalk pulseAt: pin within: timeout.!

period
    "Answer the time from one pulse to the next, in microseconds, or nil if there is no signal."

    ^Smalltalk pulsePeriodAt: pin within: timeout.!

frequency
    "Answer how many pulses arrive per second, or nil if there is no signal."

    | period |
    period := self period.
    ^period ifNotNil: [1000000 / period].!

duty
    "Answer for how much of the time the pin is high, from 0 to 1000 thousandths, or nil if there is
    no signal."

    | width period |
    width := self width.
    period := self period.
    ^(width isNil or: [period isNil]) ifFalse: [(1000.0 * width / period) rounded].! !
