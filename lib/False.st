!False methodsFor: 'logical operations'!
not
    ^true!

& other
    ^false!

| other
    ^other!

and: aBlock
    ^false!

or: aBlock
    ^aBlock value! !

!False methodsFor: 'controlling'!
ifTrue: aBlock
    ^nil!

ifFalse: aBlock
    ^aBlock value!

ifTrue: trueBlock ifFalse: falseBlock
    ^falseBlock value!

ifFalse: falseBlock ifTrue: trueBlock
    ^falseBlock value! !
