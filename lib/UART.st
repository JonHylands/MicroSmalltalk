"A serial port. What arrives is kept until it is read. Reading waits if there is nothing, and
writing if there is too much; other processes run meanwhile.

Instance variables:
    port       The number by which the firmware knows the open port, or nil once it is closed.
    arrived    A Semaphore, which the hardware signals when there is something new to read."!

Object subclass: #UART
    instanceVariableNames: 'port arrived'!

!UART class methodsFor: 'instance creation'!
tx: outPin rx: inPin
    "Answer a port that sends on outPin and receives on inPin, at 115200 baud."

    ^self tx: outPin rx: inPin baud: 115200.!

tx: outPin rx: inPin baud: baud
    "Answer a port that sends on outPin and receives on inPin, with 8 data bits and no parity. It
    replaces an earlier one with the same pins."

    ^self new initialize: {outPin. inPin. baud. nil}; yourself.!

tx: outPin rx: inPin baud: baud direction: aPin
    "Answer a port for a bus with buffers in between: aPin is high while the port sends. The port
    does not hear what it sends itself."

    ^self new initialize: {outPin. inPin. baud. aPin}; yourself.!

wire: aPin baud: baud
    "Answer a port for a bus of one wire, which sends and receives on the same pin. It does not hear
    what it sends itself."

    ^self new initialize: {aPin. nil. baud. nil}; yourself.! !

!UART methodsFor: 'initialization'!
initialize: anArray
    "Open the port. anArray has the pins to send and to receive on, the baud rate, and the
    direction pin. The hardware signals arrived whenever there is something new to read."

    arrived := Semaphore new.
    port := Smalltalk uartOpen: anArray signal: arrived.! !

!UART methodsFor: 'closing'!
close
    "Stop using the hardware and the pins. The port cannot be used after this."

    Smalltalk uartClose: port.
    port := nil.! !

!UART methodsFor: 'writing'!
write: bytes
    "Send a String or ByteArray. This waits only until all of it is in the buffer of the port, not
    until it has been sent."

    | next |
    next := 1.
    [next := next + (Smalltalk uart: port write: bytes from: next).
    next <= bytes size] whileTrue: [Smalltalk wait: 1].! !

!UART methodsFor: 'reading'!
available
    "Answer how many bytes can be read without waiting."

    ^Smalltalk uartAvailable: port.!

read
    "Answer a ByteArray with all that has arrived, which may be nothing. This does not wait."

    ^Smalltalk uart: port read: 1000000.!

next
    "Answer the next byte, and wait for it if there is none yet."

    | byte |
    [(byte := Smalltalk uartNext: port) isNil] whileTrue: [arrived wait].
    ^byte.!

next: count
    "Answer a ByteArray with the next count bytes, and wait until there are so many."

    | bytes size some |
    some := Smalltalk uart: port read: count.
    size := some size.
    size = count ifTrue: [^some].

    bytes := ByteArray new: count.
    bytes replaceFrom: 1 to: size with: some startingAt: 1.
    [size < count] whileTrue: [
        some := Smalltalk uart: port read: count - size.
        some size = 0 ifTrue: [arrived wait] ifFalse: [
            bytes replaceFrom: size + 1 to: size + some size with: some startingAt: 1.
            size := size + some size]].
    ^bytes.!

nextLine
    "Answer the next line as a String, and wait for its end. The line feed there is left out, and so
    is a carriage return before it."

    | line size byte |
    line := String new: 80.
    size := 0.
    [(byte := self next) = 10] whileFalse: [
        size = line size ifTrue: [line := line , (String new: size)].
        size := size + 1.
        line at: size put: byte asCharacter].
    (size > 0 and: [(line at: size) value = 13]) ifTrue: [size := size - 1].
    ^line copyFrom: 1 to: size.!

waitFor: count upTo: milliseconds
    "Wait until count bytes can be read, but no longer than that. Answer whether they can."

    self available >= count ifTrue: [^true].
    milliseconds timesRepeat: [
        Smalltalk wait: 1.
        self available >= count ifTrue: [^true]].
    ^false.! !
