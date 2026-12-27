Exception comment: 'Something unusual that happened. [...] on: Error do: [:e | ...] handles it.'!

!Exception class methodsFor: 'signaling'!
signal
    ^self new signal!

signal: aString
    ^self new signal: aString! !

!Exception class methodsFor: 'exception sets'!
, anExceptionClass
    "Handles both: [...] on: ZeroDivide, DeviceError do: [...]"
    ^ExceptionSet new setExceptions: {self}, anExceptionClass asExceptionArray!

asExceptionArray
    ^{self}! !

!Exception methodsFor: 'accessing'!
messageText
    ^messageText!

messageText: aString
    messageText := aString!

description
    "What went wrong, or at least the name of the class."
    ^messageText isNil ifTrue: [self class name asString] ifFalse: [messageText]! !

!Exception methodsFor: 'testing'!
isResumable
    ^true! !

!Exception methodsFor: 'signaling'!
signal
    "Have the nearest handler for this deal with it. Answers only if that resumes, or
    if there is none and defaultAction answers. The VM knows this method and its
    variable, see exceptions.c."
    | here |
    here := self findHandler.
    here == nil ifTrue: [^self defaultAction].
    self leaveTo: (here at: 2) id: (here at: 3) with: ((here at: 1) cull: self)!

signal: aString
    messageText := aString.
    ^self signal!

defaultAction
    "Nobody handles this."
    ^self failWith: self report!

report
    ^self class == Error
        ifTrue: [self description]
        ifFalse: [messageText isNil ifTrue: [self description] ifFalse: [self class name asString , ': ' , messageText]]! !

!Exception methodsFor: 'handling'!
return
    self return: nil!

return: anObject
    "The on:do: answers this. So it does with the value of the handler block, if
    that just ends."
    self isHandled.
    self leaveTo: (context at: 2) id: (context at: 3) with: anObject!

retry
    "Evaluate the receiver of the on:do: again."
    self retryUsing: nil!

retryUsing: aBlock
    "Evaluate this one instead of it."
    self isHandled.
    self retryAt: (context at: 2) id: (context at: 3) with: aBlock!

resume
    self resume: nil!

resume: anObject
    "Go on where the exception was signaled. That signal answers this."
    self isHandled.
    (self isResumable and: [(context at: 4) notNil])
        ifFalse: [^Error signal: 'this exception cannot be resumed: ' , self description].
    self leaveSignalWith: anObject!

pass
    "Let the next handler outside of this one deal with it."
    self isHandled.
    self leaveSignalWith: self signal!

outer
    "The same, but answer here if that one resumes."
    self isHandled.
    ^self signal! !

!Exception methodsFor: 'private'!
isHandled
    context isNil ifTrue: [^self error: 'this exception is not being handled']!

leaveSignalWith: anObject
    | here |
    here := context.
    context := here at: 6.
    self leaveTo: (here at: 4) id: (here at: 5) with: anObject! !
