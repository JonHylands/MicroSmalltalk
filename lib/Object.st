!Object methodsFor: 'comparing'!
~= other
    ^(self = other) not! !

!Object methodsFor: 'accessing'!
yourself
    ^self! !

!Object methodsFor: 'testing'!
isNil
    ^false!

notNil
    ^true!

isNumber
    ^false!

isInteger
    ^false!

isFloat
    ^false!

isKindOf: aClass
    ^self class == aClass or: [self class inheritsFrom: aClass]!

respondsTo: aSymbol
    ^self class canUnderstand: aSymbol! !

!Object methodsFor: 'controlling'!
ifNil: aBlock
    ^self!

ifNotNil: aBlock
    ^aBlock cull: self!

ifNil: nilBlock ifNotNil: aBlock
    ^aBlock cull: self!

ifNotNil: aBlock ifNil: nilBlock
    ^aBlock cull: self! !

!Object methodsFor: 'error handling'!
subclassResponsibility
    self error: 'my subclass should have overridden this method'! !
