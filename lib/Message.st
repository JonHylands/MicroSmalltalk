!Message methodsFor: 'accessing'!
selector
    ^selector!

arguments
    ^arguments! !

!Message methodsFor: 'evaluating'!
sendTo: anObject
    ^anObject perform: selector withArguments: arguments! !
