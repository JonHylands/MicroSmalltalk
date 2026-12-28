Board comment: 'What the table in the flash of this board says: its name, its pins, and whatever else differs from board to board. The names in it can be used as pins, such as Pin output: #led.'!

Object subclass: #Board
    instanceVariableNames: ''!

!Board class methodsFor: 'accessing'!
at: aName
    "Answer what the table has for aName: a number, or a String if it is none. It is an error if the
    table does not have that name."

    ^self at: aName ifAbsent: [self error: 'the table of this board has no ' , aName asString].!

at: aName ifAbsent: aBlock
    "Answer what the table has for aName, or the value of aBlock if it does not have that name."

    | value |
    value := Smalltalk boardValueOf: aName.
    value isNil ifTrue: [^aBlock value].
    ^value asNumber ifNil: [value].!

name
    "Answer the name of this board, or of the device that it is."

    ^self at: #name ifAbsent: ['a board without a table'].!

includes: aName
    "Answer whether the table has that name."

    ^(Smalltalk boardValueOf: aName) notNil.! !

!Board class methodsFor: 'showing'!
show
    "Show the whole table in the Transcript."

    Transcript show: Smalltalk boardTable.! !
