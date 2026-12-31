"A connection to another device. If this board has asked for it, it can use what is there:

    connection := bluetooth connectTo: device.
    level := connection characteristic: 16r2A19 in: 16r180F.
    level read first

What goes wrong is a DeviceError. The answers have to come within 10 seconds.

Instance variables:
    bluetooth          The Bluetooth that it belongs to.
    number             The number by which the firmware knows it, or nil once it has ended.
    address            Of the other device: a ByteArray with seven bytes.
    isOurs             Whether this board has asked for it.
    characteristics    An Array with a RemoteCharacteristic for each value there, or nil until somebody asks.
    asking             A Semaphore that lets one process ask at a time.
    answered           A Semaphore that is signaled when the answer is there.
    items              An Array with what has come before the answer.
    answer             What bluetoothNext has said last about it, or nil while it is awaited."!

Object subclass: #BluetoothConnection
    instanceVariableNames: 'bluetooth number address isOurs characteristics asking answered items answer'!

!BluetoothConnection methodsFor: 'initialization'!
initialize: event of: aBluetooth

    bluetooth := aBluetooth.
    number := event at: 2.
    isOurs := (event at: 3) = 1.
    address := event at: 5.
    asking := Semaphore forMutualExclusion.
    answered := Semaphore new.
    items := #().! !

!BluetoothConnection methodsFor: 'accessing'!
bluetooth

    ^bluetooth.!

address

    ^address.!

packetSize
    "Answer how many bytes a notification or a write without an answer can have. It is 20 at first, and
    more after a moment if both ends can do that. It is 0 if the connection has ended."

    ^number isNil ifTrue: [0] ifFalse: [Smalltalk bluetoothRoom: number].! !

!BluetoothConnection methodsFor: 'testing'!
isOpen

    ^number notNil.!

isOurs

    ^isOurs.! !

!BluetoothConnection methodsFor: 'closing'!
close
    "End the connection."

    number isNil ifFalse: [Smalltalk bluetoothDisconnect: number].! !

!BluetoothConnection methodsFor: 'looking around'!
characteristics
    "Answer an Array with a RemoteCharacteristic for each value of the other device."

    characteristics isNil ifTrue: [characteristics := self findCharacteristics].
    ^characteristics.!

characteristic: anId in: aServiceId
    "Answer the RemoteCharacteristic with an id, in the service with another. It is a DeviceError if there
    is none."

    | id service |
    id := BluetoothId from: anId.
    service := BluetoothId from: aServiceId.
    self characteristics do: [:each | (each id = id and: [each serviceId = service]) ifTrue: [^each]].
    ^DeviceError signal: 'the device has no such value'.! !

!BluetoothConnection methodsFor: 'private'!
findCharacteristics

    | all some |
    all := #().
    (self itemsFor: 0 from: 0 last: 0) do: [:service |
        some := (self itemsFor: 1 from: (service at: 3) last: (service at: 4)) collect: [:each |
            RemoteCharacteristic new
                initialize: each of: self service: (service at: 5) last: (service at: 4);
                yourself].
        "What describes a value is in front of the next one, whose own description is right before it."
        1 to: some size - 1 do: [:i | (some at: i) limitLast: (some at: i + 1) handle - 2].
        all := all , some].
    ^all.!

itemsFor: what from: first last: last
    "Ask for a list, and answer an Array with what bluetoothNext has said for each."

    ^asking critical: [
        self exchange: {what. number. first. last. #[]}.
        items].!

ask: what handle: handle last: last with: bytes
    "Ask something, and answer the ByteArray that comes back."

    ^asking critical: [(self exchange: {what. number. handle. last. bytes}) at: 5].!

exchange: question
    "Ask a question, wait for the answer, and answer that."

    | alarm |
    self checkOpen.
    items := #().
    answer := nil.
    Smalltalk bluetoothAsk: question.
    alarm := Timer after: 10 seconds do: [self ended: 'the device did not answer in time'].
    [[answer isNil] whileTrue: [answered wait]] ensure: [alarm stop].
    (answer isKindOf: String) ifTrue: [^DeviceError signal: answer].
    (answer at: 4) = 0 ifFalse: [
        ^DeviceError signal: 'the device refuses this, with error ' , (answer at: 4) printString].
    ^answer.!

send: bytes to: handle

    self checkOpen.
    Smalltalk bluetoothAsk: {5. number. handle. 0. bytes}.!

notify: characteristicNumber with: bytes
    "Send a new value, and wait until there is room for it. Nothing happens if the connection has ended."

    [number isNil or: [Smalltalk bluetoothNotify: number at: characteristicNumber with: bytes]]
        whileFalse: [Smalltalk wait: 5].!

checkOpen

    number isNil ifTrue: [^DeviceError signal: 'this connection has ended'].!

ended: why
    "Have whoever waits for an answer go on with this problem."

    answer isNil ifTrue: [answer := why].
    answered signal.!

take: event
    "Take what has happened with this connection: see bluetoothNext."

    | what |
    what := event at: 1.
    what == #item ifTrue: [^items := items , {event}].
    what == #answered ifTrue: [
        answer := event.
        ^answered signal].
    what == #notified ifTrue: [
        ^(characteristics ifNil: [#()]) do: [:each |
            each handle = (event at: 3) ifTrue: [each notifiedOf: (event at: 5)]]].
    what == #disconnected ifTrue: [
        number := nil.
        self ended: 'the connection has ended'].! !
