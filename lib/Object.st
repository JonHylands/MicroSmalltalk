extend: Object

~= other
    ^(self = other) not

yourself
    ^self

isNil
    ^false

notNil
    ^true

ifNil: aBlock
    ^self

ifNotNil: aBlock
    ^aBlock cull: self

ifNil: nilBlock ifNotNil: aBlock
    ^aBlock cull: self

ifNotNil: aBlock ifNil: nilBlock
    ^aBlock cull: self

isKindOf: aClass
    ^self class == aClass or: [self class inheritsFrom: aClass]

subclassResponsibility
    self error: 'my subclass should have overridden this method'

respondsTo: aSymbol
    ^self class canUnderstand: aSymbol
