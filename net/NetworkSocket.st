"What all sockets have in common: how they are opened and closed, and how they wait. While one waits,
other processes run. What goes wrong is a DeviceError. Close every socket after use, for example with
ensure:, since no more than 16 can be open.

Instance variables:
    number      The number by which the firmware knows the open socket, or nil once it is closed.
    readable    A Semaphore that is signaled when there is something new to read.
    writable    A Semaphore that is signaled when there is room to send more, or the connection is made.
    timeout     How many milliseconds to wait for the other end, or nil to wait for ever."!

Object subclass: #NetworkSocket
    instanceVariableNames: 'number readable writable timeout'!

!NetworkSocket methodsFor: 'initialization'!
initialize: anArray
    "Open the socket. anArray has its kind, a host or nil, and a port: see
    Smalltalk socketOpen:readable:writable:."

    readable := Semaphore new.
    writable := Semaphore new.
    number := Smalltalk socketOpen: anArray readable: readable writable: writable.! !

!NetworkSocket methodsFor: 'accessing'!
timeout

    ^timeout.!

timeout: milliseconds
    "Set how long to wait for the other end before that is a DeviceError, or nil for ever."

    timeout := milliseconds.!

port
    "Answer the port at this end."

    ^(Smalltalk socketEnds: self number) at: 1.!

number
    "Answer the number by which the firmware knows this socket. It is a DeviceError if it is closed."

    ^number ifNil: [DeviceError signal: 'this socket is closed'].! !

!NetworkSocket methodsFor: 'testing'!
isClosed

    ^number isNil.! !

!NetworkSocket methodsFor: 'closing'!
close
    "Close the socket. What was written before is still sent. A process that waits for this socket gets a
    DeviceError. Closing it again does nothing."

    | old |
    number isNil ifTrue: [^self].
    old := number.
    number := nil.
    Smalltalk socketClose: old.
    readable signal.
    writable signal.! !

!NetworkSocket methodsFor: 'private'!
wait: aSemaphore since: start
    "Wait until aSemaphore is signaled. It is a DeviceError if more than timeout has passed since start."

    | left alarm |
    timeout isNil ifTrue: [^aSemaphore wait].
    left := timeout - (Smalltalk millisecondsSince: start).
    left > 0 ifFalse: [^DeviceError signal: 'the other end did not answer in time'].
    alarm := Timer after: left do: [aSemaphore signal].
    [aSemaphore wait] ensure: [alarm stop].!

waitUntilOpen
    "Wait until the connection is made. It is a DeviceError, and the socket is closed, if that fails."

    | start |
    start := Smalltalk milliseconds.
    [[(Smalltalk socketState: self number) isNil] whileTrue: [self wait: writable since: start]]
        ifCurtailed: [self close].! !
