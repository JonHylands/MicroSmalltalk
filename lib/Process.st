Process comment: 'An activity of its own, made with fork. It runs until it waits, or until one with a higher priority wants to.'!

!Process methodsFor: 'accessing'!
name
    "Answer the name that the list of processes shows."

    ^name.!

name: aString

    name := aString.!

priority
    "Answer how important this process is. One with a higher number runs first."

    ^priority.!

error
    "Answer the error that stopped this process, or nil if there was none."

    ^error.! !

!Process methodsFor: 'testing'!
isTerminated
    "Answer whether this process has come to its end, or was terminated."

    ^self state == #terminated.! !
