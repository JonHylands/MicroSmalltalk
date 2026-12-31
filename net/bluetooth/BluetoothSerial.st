"A stream of bytes to a phone or computer, like a serial port. It uses the service that Nordic has made up, which
many apps know as UART:

    serial := BluetoothSerial named: 'robot'.
    serial write: 'hello'.
    serial nextLine

What is written while nobody listens is lost. If several are connected all of them get it.

Instance variables:
    bluetooth    The Bluetooth that it uses.
    output       The BluetoothCharacteristic for what is written.
    buffer       A ByteArray with what has arrived and has not been read.
    arrived      A Semaphore that is signaled when there is more."!

Object subclass: #BluetoothSerial
    instanceVariableNames: 'bluetooth output buffer arrived'!

!BluetoothSerial class methodsFor: 'instance creation'!
named: aString
    "Start Bluetooth, and let others connect."

    ^self new initialize: aString; yourself.! !

!BluetoothSerial methodsFor: 'initialization'!
initialize: aString

    | service input |
    buffer := #[].
    arrived := Semaphore new.
    service := BluetoothService id: '6E400001-B5A3-F393-E0A9-E50E24DCCA9E'.
    input := service add: '6E400002-B5A3-F393-E0A9-E50E24DCCA9E' for: #(write writeWithoutAnswer).
    output := service add: '6E400003-B5A3-F393-E0A9-E50E24DCCA9E' for: #(notify).
    input whenWritten: [:bytes | self take: bytes].
    bluetooth := Bluetooth named: aString.
    bluetooth
        addService: service;
        start;
        advertise.! !

!BluetoothSerial methodsFor: 'accessing'!
bluetooth

    ^bluetooth.! !

!BluetoothSerial methodsFor: 'testing'!
isConnected
    "Answer whether somebody listens."

    ^output hasSubscribers.! !

!BluetoothSerial methodsFor: 'closing'!
close

    bluetooth stop.! !

!BluetoothSerial methodsFor: 'writing'!
write: bytes
    "Send a String or ByteArray, in as many packets as it takes."

    | first size |
    first := 1.
    [self isConnected and: [first <= bytes size]] whileTrue: [
        size := bluetooth connections inject: 512 into: [:least :each | least min: each packetSize].
        size < 1 ifTrue: [size := 20].
        output notify: (bytes copyFrom: first to: (first + size - 1 min: bytes size)).
        first := first + size].! !

!BluetoothSerial methodsFor: 'reading'!
available
    "Answer how many bytes can be read without waiting."

    ^buffer size.!

read
    "Answer a ByteArray with all that has arrived, which may be nothing. This does not wait."

    ^self take: buffer size from: buffer.!

next: count
    "Answer a ByteArray with the next count bytes, and wait until there are so many."

    [buffer size >= count] whileFalse: [arrived wait].
    ^self take: count from: buffer.!

nextLine
    "Answer the next line as a String, and wait for its end. The line feed there is left out, and so
    is a carriage return before it."

    | end line |
    [(end := buffer indexOf: 10 from: 1) = 0] whileTrue: [arrived wait].
    line := self take: end from: buffer.
    end := end - 1.
    (end > 0 and: [(line at: end) = 13]) ifTrue: [end := end - 1].
    ^(String new: end) replaceFrom: 1 to: end with: line startingAt: 1; yourself.! !

!BluetoothSerial methodsFor: 'private'!
take: bytes
    "Keep what has arrived, but no more than 8000 bytes if nobody reads them."

    buffer size + bytes size > 8000 ifFalse: [buffer := buffer , bytes].
    arrived signal.!

take: count from: bytes

    buffer := bytes copyFrom: count + 1 to: bytes size.
    ^bytes copyFrom: 1 to: count.! !
