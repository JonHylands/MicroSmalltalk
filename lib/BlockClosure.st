!BlockClosure methodsFor: 'controlling'!
whileTrue: aBlock
    [self value] whileTrue: [aBlock value].
    ^nil!

whileFalse: aBlock
    [self value] whileFalse: [aBlock value].
    ^nil!

whileTrue
    [self value] whileTrue.
    ^nil!

whileFalse
    [self value] whileFalse.
    ^nil!

repeat
    [self value] repeat! !

!BlockClosure methodsFor: 'evaluating'!
cull: anObject
    ^self numArgs = 0 ifTrue: [self value] ifFalse: [self value: anObject]! !
