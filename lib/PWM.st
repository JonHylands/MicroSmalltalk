"A pin that is high for part of the time, over and over: for servos, motor
drivers and dimming."!

Object subclass: #PWM
    instanceVariableNames: 'pin frequency'!

!PWM class methodsFor: 'instance creation'!
pin: aPin frequency: hertz
    "Low until told otherwise."
    ^self new setPin: aPin frequency: hertz!

servo: aPin
    "50 times per second. Then send pulse: 1500 for the middle."
    ^self pin: aPin frequency: 50! !

!PWM methodsFor: 'initialization'!
setPin: aPin frequency: hertz
    hertz < 1 ifTrue: [^self error: 'the frequency must be 1 or more'].
    pin := aPin.
    frequency := hertz rounded.
    self pulse: 0! !

!PWM methodsFor: 'output'!
duty: perThousand
    "0 is low, 1000 is high."
    Smalltalk pwm: pin frequency: frequency nanoseconds: (1000000000 // frequency // 1000 * perThousand + perThousand) rounded!

pulse: microseconds
    self pulseNanoseconds: microseconds * 1000!

pulseNanoseconds: nanoseconds
    Smalltalk pwm: pin frequency: frequency nanoseconds: nanoseconds rounded!

stop
    "The pin stays low."
    Smalltalk pwm: pin frequency: 0 nanoseconds: 0! !
