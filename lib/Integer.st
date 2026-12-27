!Integer methodsFor: 'enumerating'!
timesRepeat: aBlock
    1 to: self do: [:i | aBlock value]! !

!Integer methodsFor: 'converting'!
truncated
    ^self!

rounded
    ^self!

floor
    ^self!

ceiling
    ^self! !

!Integer methodsFor: 'arithmetic'!
raisedTo: aNumber
    "An integer, unless the exponent is a Float or negative."
    | result |
    (aNumber isInteger and: [aNumber >= 0]) ifFalse: [^self asFloat raisedTo: aNumber].
    result := 1.
    aNumber timesRepeat: [result := result * self].
    ^result! !

!Integer methodsFor: 'testing'!
isInteger
    ^true!

even
    ^(self bitAnd: 1) = 0!

odd
    ^(self bitAnd: 1) = 1! !
