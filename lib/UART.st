"A serial port. What arrives is kept until it is read. Reading waits if there is
nothing, and writing if there is too much; other processes run meanwhile."!

Object subclass: #UART
    instanceVariableNames: 'port arrived'!

!UART class methodsFor: 'instance creation'!
tx: outPin rx: inPin
    ^self tx: outPin rx: inPin baud: 115200!

tx: outPin rx: inPin baud: baud
    "8 data bits, no parity. Another one with the same pins replaces this."
    ^self new setConnection: {outPin. inPin. baud. nil}!

tx: outPin rx: inPin baud: baud direction: aPin
    "For a bus with buffers in between: aPin is high while this sends. It does not hear itself."
    ^self new setConnection: {outPin. inPin. baud. aPin}!

wire: aPin baud: baud
    "For a bus of one wire, to send and receive on the same pin. It does not hear itself."
    ^self new setConnection: {aPin. nil. baud. nil}! !

!UART methodsFor: 'initialization'!
setConnection: anArray
    arrived := Semaphore new.
    port := Smalltalk uartOpen: anArray signal: arrived!

close
    Smalltalk uartClose: port.
    port := nil! !

!UART methodsFor: 'writing'!
write: bytes
    "A String or ByteArray"
    | i |
    i := 1.
    [i := i + (Smalltalk uart: port write: bytes from: i).
    i <= bytes size] whileTrue: [Smalltalk wait: 1]! !

!UART methodsFor: 'reading'!
available
    "How many bytes can be read without waiting"
    ^Smalltalk uartAvailable: port!

read
    "Whatever there is, perhaps nothing. Does not wait."
    ^Smalltalk uart: port read: 1000000!

next
    "The next byte"
    | byte |
    [(byte := Smalltalk uartNext: port) isNil] whileTrue: [arrived wait].
    ^byte!

next: count
    | bytes n some |
    bytes := ByteArray new: count.
    n := 0.
    [n < count] whileTrue: [
        some := Smalltalk uart: port read: count - n.
        some size = 0 ifTrue: [arrived wait] ifFalse: [
            bytes replaceFrom: n + 1 to: n + some size with: some startingAt: 1.
            n := n + some size]].
    ^bytes!

nextLine
    "A String, without the line feed at its end or the carriage return before that"
    | line n byte |
    line := String new: 80.
    n := 0.
    [(byte := self next) = 10] whileFalse: [
        n = line size ifTrue: [line := line , (String new: n)].
        line at: (n := n + 1) put: byte asCharacter].
    (n > 0 and: [(line at: n) value = 13]) ifTrue: [n := n - 1].
    ^line copyFrom: 1 to: n!

waitFor: count upTo: milliseconds
    "Answer whether that many bytes have arrived in time."
    milliseconds timesRepeat: [
        self available >= count ifTrue: [^true].
        Smalltalk wait: 1].
    ^self available >= count! !
