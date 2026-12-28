"Values that a program saves in the flash of its board, to have them after the power was off:

    Settings at: #busId put: 132.
    Settings at: #busId ifAbsent: [140]

A value is a number, a String, a Symbol, a ByteArray of up to 512 bytes, or a Boolean. Putting another
program, board table or firmware on the board keeps them.

Saving takes a moment in which nothing else runs, so do not do that all the time: it is for what
changes now and then. When there is no room any more, that is a DeviceError until the board
restarts, which makes room if some values are old. For more than 512 bytes, use a File."!

Object subclass: #Settings
    instanceVariableNames: ''!

!Settings class methodsFor: 'accessing'!
at: aName
    "Answer the value that was saved under aName. It is an error if there is none."

    ^self at: aName ifAbsent: [self error: 'there is no setting ' , aName asString].!

at: aName ifAbsent: aBlock
    "Answer the value that was saved under aName, or the value of aBlock if there is none."

    ^(Smalltalk settingAt: aName) ifNil: [aBlock value].!

at: aName put: aValue
    "Save aValue under aName, instead of what was there. Saving the same value again does nothing."

    aValue isNil ifTrue: [^self error: 'nil cannot be saved'].
    ^Smalltalk settingAt: aName put: aValue.!

includes: aName
    "Answer whether a value was saved under aName."

    ^(Smalltalk settingAt: aName) notNil.!

remove: aName
    "Forget what was saved under aName, if there is anything."

    Smalltalk settingAt: aName put: nil.! !

!Settings class methodsFor: 'showing'!
show
    "Show all names and values in the Transcript."

    | number name |
    number := 1.
    [(name := Smalltalk settingName: number) notNil] whileTrue: [
        Transcript show: name , ' = ' , (self at: name) printString; cr.
        number := number + 1].! !
