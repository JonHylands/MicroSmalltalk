Process comment: 'An activity of its own, made with fork. It runs until it waits, or until one with a higher priority wants to.'!

!Process methodsFor: 'accessing'!
name
    ^name!

name: aString
    name := aString!

priority
    ^priority!

error
    "What stopped this process, or nil."
    ^error! !

!Process methodsFor: 'testing'!
isTerminated
    ^self state == #terminated! !
