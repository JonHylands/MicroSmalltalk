"A TCP connection, with or without encryption:

    socket := Socket connectTo: 'example.com' port: 80.
    [socket write: 'hello'. answer := socket nextLine] ensure: [socket close].

An encrypted connection checks that the other end has a certificate for its name, but not the dates
in it.

Instance variables:
    buffer    A ByteArray with what has arrived.
    next      The index of its first byte that has not been read yet."!

NetworkSocket subclass: #Socket
    instanceVariableNames: 'buffer next'!

!Socket class methodsFor: 'instance creation'!
connectTo: host port: port
    "Connect to a host, given by its name or its address, and answer the connection. This waits for it, up
    to 15 seconds. It is a DeviceError if there is none."

    ^self connectTo: host port: port timeout: 15 seconds.!

connectTo: host port: port timeout: milliseconds
    "The same, but wait no longer than that, now and later: see timeout:."

    ^self new
        initialize: {0. host. port};
        timeout: milliseconds;
        waitUntilOpen;
        yourself.!

connectSecurelyTo: host port: port
    "Connect with encryption (TLS), and answer the connection. This takes a second or two."

    ^self new
        initialize: {1. host. port};
        waitUntilOpen;
        yourself.!

acceptedBy: listener
    "Answer the next connection that somebody made to the listening socket with this number, or nil if
    there is none. This does not wait."

    | socket |
    socket := self new.
    ^(socket initializeFrom: listener) ifTrue: [socket].! !

!Socket class methodsFor: 'names'!
addressOf: host
    "Answer the address of a host as a String, such as '192.168.1.20'. It is a DeviceError if nobody
    knows the name."

    | socket |
    socket := self new.
    socket
        initialize: {3. host. 0};
        waitUntilOpen.
    ^[socket otherAddress] ensure: [socket close].! !

!Socket methodsFor: 'initialization'!
initialize: anArray

    buffer := #[].
    next := 1.
    timeout := 15 seconds.
    super initialize: anArray.!

initializeFrom: listener
    "Take over the next connection of a listening socket. Answer whether there was one."

    buffer := #[].
    next := 1.
    timeout := 15 seconds.
    readable := Semaphore new.
    writable := Semaphore new.
    number := Smalltalk socketAccept: listener readable: readable writable: writable.
    ^number notNil.! !

!Socket methodsFor: 'accessing'!
otherAddress
    "Answer the address of the other end as a String."

    ^(Smalltalk socketEnds: self number) at: 2.!

otherPort

    ^(Smalltalk socketEnds: self number) at: 3.! !

!Socket methodsFor: 'writing'!
write: bytes
    "Send a String or ByteArray. This waits only until there is room for all of it, not until it has
    arrived."

    | first sent start |
    first := 1.
    start := Smalltalk milliseconds.
    [first <= bytes size] whileTrue: [
        sent := Smalltalk socket: self number write: bytes from: first.
        sent = 0
            ifTrue: [self wait: writable since: start]
            ifFalse: [
                first := first + sent.
                start := Smalltalk milliseconds]].! !

!Socket methodsFor: 'testing'!
atEnd
    "Answer whether the other end has closed the connection and all has been read. This waits until
    that is known, so until more arrives if it is not."

    ^self waitForMore not.! !

!Socket methodsFor: 'reading'!
read
    "Answer a ByteArray with what has arrived. Wait if that is nothing yet. It is empty if the other end
    has closed the connection."

    | bytes |
    self waitForMore.
    bytes := buffer copyFrom: next to: buffer size.
    buffer := #[].
    next := 1.
    ^bytes.!

readNow
    "Answer a ByteArray with what has arrived, or nil if that is nothing yet. It is empty if the other end
    has closed the connection. This does not wait."

    ^next <= buffer size ifTrue: [self read] ifFalse: [Smalltalk socket: self number read: 2048].!

next
    "Answer the next byte, and wait for it."

    self waitForMore ifFalse: [^self failAtEnd].
    next := next + 1.
    ^buffer at: next - 1.!

next: count
    "Answer a ByteArray with the next count bytes, and wait until there are so many. It is a DeviceError
    if the connection ends before."

    | bytes size some |
    bytes := ByteArray new: count.
    size := 0.
    [size < count] whileTrue: [
        self waitForMore ifFalse: [^self failAtEnd].
        some := count - size min: buffer size - next + 1.
        bytes replaceFrom: size + 1 to: size + some with: buffer startingAt: next.
        next := next + some.
        size := size + some].
    ^bytes.!

nextLine
    "Answer the next line as a String, and wait for its end. The line feed there is left out, and so
    is a carriage return before it. It is a DeviceError if a line is longer than 8000 characters."

    | line end |
    line := ''.
    [self waitForMore ifFalse: [^self failAtEnd].
    end := buffer indexOf: 10 from: next.
    end = 0] whileTrue: [
        line := line , (self stringTo: buffer size).
        line size > 8000 ifTrue: [^DeviceError signal: 'this line is too long']].
    line := line , (self stringTo: end - 1).
    next := end + 1.
    (line notEmpty and: [line last value = 13]) ifTrue: [^line copyFrom: 1 to: line size - 1].
    ^line.! !

!Socket methodsFor: 'private'!
waitForMore
    "Wait until there is something in buffer. Answer false if the connection has ended."

    | start bytes |
    next <= buffer size ifTrue: [^true].
    start := Smalltalk milliseconds.
    [(bytes := Smalltalk socket: self number read: 2048) isNil] whileTrue: [self wait: readable since: start].
    buffer := bytes.
    next := 1.
    ^buffer notEmpty.!

stringTo: end
    "Answer a String with the bytes in buffer from next to end, and leave them behind."

    | string |
    string := String new: end - next + 1.
    string replaceFrom: 1 to: string size with: buffer startingAt: next.
    next := end + 1.
    ^string.!

failAtEnd

    ^DeviceError signal: 'the other end has closed the connection'.! !
