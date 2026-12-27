!True methodsFor: 'logical operations'!
not
    ^false!

& other
    ^other!

| other
    ^true!

and: aBlock
    ^aBlock value!

or: aBlock
    ^true! !

!True methodsFor: 'controlling'!
ifTrue: aBlock
    ^aBlock value!

ifFalse: aBlock
    ^nil!

ifTrue: trueBlock ifFalse: falseBlock
    ^trueBlock value!

ifFalse: falseBlock ifTrue: trueBlock
    ^trueBlock value! !
