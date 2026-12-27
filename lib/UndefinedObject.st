extend: UndefinedObject

isNil
    ^true

notNil
    ^false

ifNil: aBlock
    ^aBlock value

ifNotNil: aBlock
    ^nil

ifNil: nilBlock ifNotNil: aBlock
    ^nilBlock value

ifNotNil: aBlock ifNil: nilBlock
    ^nilBlock value
