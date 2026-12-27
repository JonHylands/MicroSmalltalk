!Magnitude methodsFor: 'comparing'!
max: other
    ^self > other ifTrue: [self] ifFalse: [other]!

min: other
    ^self < other ifTrue: [self] ifFalse: [other]!

between: low and: high
    ^self >= low and: [self <= high]! !
