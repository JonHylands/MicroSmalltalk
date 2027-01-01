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

isMemberOf: aClass
    "Answer whether this is an instance of aClass itself, and not of a subclass."

    ^self class == aClass!

respondsTo: aSymbol
    ^self class canUnderstand: aSymbol! !

!Object methodsFor: 'reflection'!
instVarNamed: aString
    "Answer the instance variable with that name, a String or a Symbol."

    ^self instVarAt: (self class instVarIndexFor: aString)!

instVarNamed: aString put: anObject
    "Set the instance variable with that name, and answer anObject. See instVarAt:put:."

    ^self instVarAt: (self class instVarIndexFor: aString) put: anObject! !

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
