!Number methodsFor: 'enumerating'!
to: stop do: aBlock
    | i |
    i := self.
    [i <= stop] whileTrue: [aBlock value: i. i := i + 1]!

to: stop by: step do: aBlock
    | i |
    i := self.
    step = 0 ifTrue: [self error: 'step must not be zero'].
    step > 0 ifTrue: [[i <= stop] whileTrue: [aBlock value: i. i := i + step]] ifFalse: [[i >= stop] whileTrue: [aBlock value: i. i := i + step]]! !

!Number methodsFor: 'arithmetic'!
negated
    ^0 - self!

abs
    ^self < 0 ifTrue: [self negated] ifFalse: [self]!

squared
    ^self * self! !

!Number methodsFor: 'testing'!
isZero
    ^self = 0!

isNumber
    ^true! !

!Number methodsFor: 'converting'!
asInteger
    ^self truncated!

roundTo: aNumber
    "3.14159 roundTo: 0.01. Dividing by 100 is more exact than multiplying by 0.01."
    | parts |
    (aNumber isFloat and: [aNumber > 0 and: [aNumber < 1]]) ifTrue: [
        parts := (1 / aNumber) rounded.
        (parts * aNumber - 1) abs < 0.00001 ifTrue: [^(self * parts) rounded / parts]].
    ^(self / aNumber) rounded * aNumber!

degreesToRadians
    ^self * 0.01745329!

radiansToDegrees
    ^self * 57.29578! !

!Number methodsFor: 'mathematical functions'!
sqrt
    ^self asFloat sqrt!

sin
    "Angles are in radians."
    ^self asFloat sin!

cos
    ^self asFloat cos!

tan
    ^self asFloat tan!

arcSin
    ^self asFloat arcSin!

arcCos
    ^self asFloat arcCos!

arcTan
    ^self asFloat arcTan!

arcTan: x
    "The angle to the point x @ self, in all four quadrants."
    ^self asFloat arcTan: x!

exp
    ^self asFloat exp!

ln
    ^self asFloat ln! !

!Number methodsFor: 'time'!
milliseconds
    "Answer the receiver's value as whole milliseconds. All times are, up to 12 days:
    Smalltalk wait: 1.5 seconds."

    ^self rounded.!

ms
    "Answer the receiver's value as whole milliseconds."

    ^self milliseconds.!

second
    "Answer the receiver's value, in seconds, as milliseconds."

    ^self seconds.!

seconds
    "Answer the receiver's value, in seconds, as milliseconds."

    ^(self * 1000) rounded.!

minute
    "Answer the receiver's value, in minutes, as milliseconds."

    ^self minutes.!

minutes
    "Answer the receiver's value, in minutes, as milliseconds."

    ^(self * 60000) rounded.!

hour
    "Answer the receiver's value, in hours, as milliseconds."

    ^self hours.!

hours
    "Answer the receiver's value, in hours, as milliseconds."

    ^(self * 3600000) rounded.!

day
    "Answer the receiver's value, in days, as milliseconds."

    ^self days.!

days
    "Answer the receiver's value, in days, as milliseconds."

    ^(self * 86400000) rounded.! !
