!Metaclass methodsFor: 'accessing'!
soleInstance
    ^thisClass!

name
    ^thisClass name asString , ' class'! !

!Metaclass methodsFor: 'hierarchy'!
subclasses

    ^(Smalltalk allClasses collect: [:each | each class]) select: [:each | each superclass == self]!

allSubclasses

    ^(Smalltalk allClasses collect: [:each | each class]) select: [:each | each inheritsFrom: self]! !
