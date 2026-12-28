"A pretend lamp. It only remembers how bright it is and says what it does."!

Object subclass: #Lamp
    instanceVariableNames: 'name level'!

!Lamp class methodsFor: 'instance creation'!
named: aString
    ^self new setName: aString; yourself! !

!Lamp methodsFor: 'initialization'!
setName: aString
    name := aString.
    level := 0! !

!Lamp methodsFor: 'accessing'!
level
    ^level! !

!Lamp methodsFor: 'switching'!
dimTo: percent
    (percent between: 0 and: 100) ifFalse: [self error: 'level out of range'].
    level := percent.
    Transcript show: name; show: ' lamp at '; print: level; cr!

on
    self dimTo: 100!

off
    self dimTo: 0! !
