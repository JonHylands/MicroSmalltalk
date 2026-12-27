"For tests: stands in for a UART. What is written goes to the other end, or is kept."!

Object subclass: #Line
    instanceVariableNames: 'waiting arrived other'!

!Line class methodsFor: 'instance creation'!
new
    ^super new clear! !

!Line methodsFor: 'initialization'!
clear
    waiting := #[].
    arrived := Semaphore new!

other: aLine
    other := aLine! !

!Line methodsFor: 'bytes'!
put: bytes
    waiting := waiting , bytes.
    arrived signal!

taken
    "Everything that has come here"
    ^self read!

write: bytes
    other put: bytes!

read
    | bytes |
    bytes := waiting.
    waiting := #[].
    ^bytes!

next
    ^(self next: 1) at: 1!

next: count
    | bytes |
    [waiting size < count] whileTrue: [arrived wait].
    bytes := waiting copyFrom: 1 to: count.
    waiting := waiting copyFrom: count + 1 to: waiting size.
    ^bytes!

waitFor: count upTo: milliseconds
    milliseconds timesRepeat: [
        waiting size >= count ifTrue: [^true].
        Smalltalk wait: 1].
    ^waiting size >= count! !
