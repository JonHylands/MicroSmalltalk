!ArrayedCollection class methodsFor: 'instance creation'!
with: anObject
    ^(self new: 1) at: 1 put: anObject; yourself! !

!ArrayedCollection methodsFor: 'private'!
species
    ^self class! !

!ArrayedCollection methodsFor: 'accessing'!
first
    ^self at: 1!

last
    ^self at: self size!

indexOf: anObject
    1 to: self size do: [:i | (self at: i) = anObject ifTrue: [^i]].
    ^0! !

!ArrayedCollection methodsFor: 'enumerating'!
do: aBlock
    1 to: self size do: [:i | aBlock value: (self at: i)]!

reverseDo: aBlock
    self size to: 1 by: -1 do: [:i | aBlock value: (self at: i)]!

doWithIndex: aBlock
    1 to: self size do: [:i | aBlock value: (self at: i) value: i]!

collect: aBlock
    | r |
    r := self species new: self size.
    1 to: self size do: [:i | r at: i put: (aBlock value: (self at: i))].
    ^r!

select: aBlock
    | r n |
    r := self species new: self size.
    n := 0.
    self do: [:each | (aBlock value: each) ifTrue: [r at: (n := n + 1) put: each]].
    ^r copyFrom: 1 to: n!

reject: aBlock
    ^self select: [:each | (aBlock value: each) not]! !

!ArrayedCollection methodsFor: 'copying'!
copyFrom: start to: stop
    | r |
    r := self species new: stop - start + 1.
    start to: stop do: [:i | r at: i - start + 1 put: (self at: i)].
    ^r!

reversed
    | r n |
    n := self size.
    r := self species new: n.
    1 to: n do: [:i | r at: i put: (self at: n + 1 - i)].
    ^r! !
