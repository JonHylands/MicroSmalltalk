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
    ^self = 0! !
