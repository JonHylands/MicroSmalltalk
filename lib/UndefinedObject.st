!UndefinedObject methodsFor: 'testing'!
isNil
    ^true!

notNil
    ^false! !

!UndefinedObject methodsFor: 'controlling'!
ifNil: aBlock
    ^aBlock value!

ifNotNil: aBlock
    ^nil!

ifNil: nilBlock ifNotNil: aBlock
    ^nilBlock value!

ifNotNil: aBlock ifNil: nilBlock
    ^nilBlock value! !
