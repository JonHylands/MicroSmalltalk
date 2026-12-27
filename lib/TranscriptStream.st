!TranscriptStream methodsFor: 'writing'!
cr
    self show: ((String new: 1) at: 1 put: 10 asCharacter; yourself)!

print: anObject
    self show: anObject printString! !
