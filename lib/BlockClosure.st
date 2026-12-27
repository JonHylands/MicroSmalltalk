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

!BlockClosure methodsFor: 'scheduling'!
fork
    "Run this block in a process of the same priority. At the prompt, that is
    userSchedulingPriority, so that the prompt stays usable."
    ^self newProcess resume!

forkAt: priority
    ^self newProcess priority: priority; resume! !
