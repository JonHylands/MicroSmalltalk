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

!BlockClosure methodsFor: 'unwinding'!
ensure: aBlock
    "Evaluate aBlock after this one, however this one ends: normally, by ^, by an
    error or because its process is terminated. The VM knows the variables of this
    method and sets the last two, see unwind() in process.c."
    | result done home id |
    result := self value.
    done := true.
    aBlock value.
    id == nil ifFalse: [self unwindTo: home id: id with: result].
    ^result!

ifCurtailed: aBlock
    "Evaluate aBlock only if this one does not end normally."
    | result done home id |
    result := self value.
    done := true.
    id == nil ifFalse: [aBlock value. self unwindTo: home id: id with: result].
    ^result! !
