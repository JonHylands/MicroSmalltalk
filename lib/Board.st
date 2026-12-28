Board comment: 'What the table in the flash of this board says: its name, its pins, and whatever else differs from board to board. The names in it can be used as pins, such as Pin output: #led.'!

Object subclass: #Board
    instanceVariableNames: ''!

!Board class methodsFor: 'accessing'!
at: aName
    "A number, or a String if it is none"
    ^self at: aName ifAbsent: [self error: 'the table of this board has no ' , aName asString]!

at: aName ifAbsent: aBlock
    | value |
    value := Smalltalk boardValueOf: aName.
    value isNil ifTrue: [^aBlock value].
    ^value asNumber ifNil: [value]!

name
    ^self at: #name ifAbsent: ['a board without a table']!

includes: aName
    ^(Smalltalk boardValueOf: aName) notNil! !

!Board class methodsFor: 'showing'!
show
    Transcript show: Smalltalk boardTable! !
