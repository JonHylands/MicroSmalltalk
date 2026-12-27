Object subclass: #Delay
    instanceVariableNames: 'milliseconds'!

!Delay class methodsFor: 'instance creation'!
forMilliseconds: aNumber
    ^self new setMilliseconds: aNumber!

forSeconds: aNumber
    ^self forMilliseconds: aNumber * 1000! !

!Delay methodsFor: 'initialization'!
setMilliseconds: aNumber
    milliseconds := aNumber rounded! !

!Delay methodsFor: 'waiting'!
wait
    "Other processes run meanwhile."
    Smalltalk wait: milliseconds! !
