"A pretend robot leg. It only remembers its angle and says what it does."!

Object subclass: #Leg
    instanceVariableNames: 'name angle'!

!Leg class methodsFor: 'instance creation'!
named: aString
    ^self new setName: aString; yourself! !

!Leg methodsFor: 'initialization'!
setName: aString
    name := aString.
    angle := 0! !

!Leg methodsFor: 'accessing'!
angle
    ^angle! !

!Leg methodsFor: 'moving'!
moveTo: degrees
    "Refuse angles that would break the leg."
    (degrees between: -45 and: 45) ifFalse: [self error: 'angle out of range'].
    angle := degrees.
    Transcript show: name; show: ' leg at '; print: angle; cr!

lift
    self moveTo: 30!

lower
    self moveTo: 0! !
