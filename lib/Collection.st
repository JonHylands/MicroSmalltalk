!Collection methodsFor: 'testing'!
isEmpty
    ^self size = 0!

notEmpty
    ^self size > 0!

anySatisfy: aBlock
    self do: [:each | (aBlock value: each) ifTrue: [^true]].
    ^false!

allSatisfy: aBlock
    self do: [:each | (aBlock value: each) ifFalse: [^false]].
    ^true!

includes: anObject
    ^self anySatisfy: [:each | each = anObject]! !

!Collection methodsFor: 'enumerating'!
do: aBlock
    self subclassResponsibility!

do: aBlock separatedBy: gap
    | first |
    first := true.
    self do: [:each | first ifTrue: [first := false] ifFalse: [gap value]. aBlock value: each]!

inject: start into: aBlock
    | acc |
    acc := start.
    self do: [:each | acc := aBlock value: acc value: each].
    ^acc!

detect: aBlock ifNone: none
    self do: [:each | (aBlock value: each) ifTrue: [^each]].
    ^none value! !
