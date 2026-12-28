"A pin that the hardware switches high and low over and over, at a fixed frequency: for servos,
motor drivers and dimming. How long it is high each time is set as a share, with duty:, or as a
time, with pulse:.

Instance variables:
    pin          The number or name of the pin.
    frequency    How many pulses there are per second."!

Object subclass: #PWM
    instanceVariableNames: 'pin frequency'!

!PWM class methodsFor: 'instance creation'!
pin: aPin frequency: hertz
    "Answer an output with that many pulses per second. It stays low until it is told how long they
    are."

    ^self new initialize: aPin frequency: hertz; yourself.!

servo: aPin
    "Answer an output for a servo, with 50 pulses per second. pulse: 1500 is the middle, and most
    servos go from 1000 to 2000. There are no pulses until then, so the servo does not move."

    ^self pin: aPin frequency: 50.! !

!PWM methodsFor: 'initialization'!
initialize: aPin frequency: hertz

    hertz < 1 ifTrue: [^self error: 'the frequency must be 1 or more'].
    pin := aPin.
    frequency := hertz rounded.
    self pulse: 0.! !

!PWM methodsFor: 'output'!
duty: perThousand
    "Set for how much of the time the pin is high: 0 is never, 500 is half, and 1000 is always."

    | nanosecondsPerThousandth |
    nanosecondsPerThousandth := 1000000000 // frequency // 1000.
    self pulseNanoseconds: nanosecondsPerThousandth * perThousand + perThousand.!

pulse: microseconds
    "Set how long the pin is high each time."

    self pulseNanoseconds: microseconds * 1000.!

pulseNanoseconds: nanoseconds
    "Set how long the pin is high each time. The hardware goes on with that by itself."

    Smalltalk pwm: pin frequency: frequency nanoseconds: nanoseconds rounded.!

stop
    "End the pulses. The pin stays low."

    Smalltalk pwm: pin frequency: 0 nanoseconds: 0.! !
