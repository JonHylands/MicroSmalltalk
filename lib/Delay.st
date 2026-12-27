Object subclass: #Delay
    instanceVariableNames: 'milliseconds'!

!Delay class methodsFor: 'instance creation'!
forMilliseconds: anInteger
    ^self new setMilliseconds: anInteger!

forSeconds: anInteger
    ^self forMilliseconds: anInteger * 1000! !

!Delay methodsFor: 'initialization'!
setMilliseconds: anInteger
    milliseconds := anInteger! !

!Delay methodsFor: 'waiting'!
wait
    "Other processes run meanwhile."
    Smalltalk wait: milliseconds! !
