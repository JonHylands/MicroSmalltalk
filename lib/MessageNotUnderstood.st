MessageNotUnderstood comment: 'resume: answers for the method that is missing.'!

!MessageNotUnderstood methodsFor: 'accessing'!
message
    ^message!

receiver
    ^receiver! !

!MessageNotUnderstood methodsFor: 'testing'!
isResumable
    ^true! !

!MessageNotUnderstood methodsFor: 'signaling'!
report
    ^self description! !
