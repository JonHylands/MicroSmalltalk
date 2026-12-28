"A time to wait for: (Delay for: 2 seconds) wait. It is the same as Smalltalk wait: 2 seconds."!

Object subclass: #Delay
    instanceVariableNames: 'milliseconds'!

!Delay class methodsFor: 'instance creation'!
for: milliseconds
    "Answer a delay of that many milliseconds. It does not begin before wait is sent."

    ^self new initialize: milliseconds; yourself.!

forMilliseconds: aNumber
    "Answer a delay of that many milliseconds, as for: does. Other Smalltalks have this one."

    ^self for: aNumber.!

forSeconds: aNumber
    "Answer a delay of that many seconds."

    ^self for: aNumber seconds.! !

!Delay methodsFor: 'initialization'!
initialize: aNumber

    milliseconds := aNumber rounded.! !

!Delay methodsFor: 'waiting'!
wait
    "Hold up the process that sends this for that time. Other processes run meanwhile."

    Smalltalk wait: milliseconds.! !
