!Integer methodsFor: 'enumerating'!
timesRepeat: aBlock
    1 to: self do: [:i | aBlock value]! !

!Integer methodsFor: 'testing'!
even
    ^(self bitAnd: 1) = 0!

odd
    ^(self bitAnd: 1) = 1! !
