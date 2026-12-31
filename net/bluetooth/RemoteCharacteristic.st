"A value of another device: see BluetoothConnection.

Instance variables:
    connection     The BluetoothConnection to the device.
    serviceId      The id of the service that it is part of, a ByteArray.
    id             Its own.
    handle         The number that the device has for it.
    last           The last number that can be about it.
    flags          What can be done with it, as Bluetooth writes it.
    notifyBlock    What to evaluate when the device sends a new value, or nil."!

Object subclass: #RemoteCharacteristic
    instanceVariableNames: 'connection serviceId id handle last flags notifyBlock'!

!RemoteCharacteristic methodsFor: 'initialization'!
initialize: item of: aConnection service: aServiceId last: lastHandle

    connection := aConnection.
    serviceId := aServiceId.
    handle := item at: 3.
    flags := item at: 4.
    id := item at: 5.
    last := lastHandle.! !

!RemoteCharacteristic methodsFor: 'accessing'!
id

    ^id.!

serviceId

    ^serviceId.!

handle

    ^handle.! !

!RemoteCharacteristic methodsFor: 'testing'!
canBe: use
    "Answer whether the device allows a use: #read, #write, #writeWithoutAnswer, #notify or #indicate."

    ^(flags bitAnd: (BluetoothCharacteristic flagsFor: {use})) > 0.! !

!RemoteCharacteristic methodsFor: 'using'!
read
    "Ask the device for the value, and answer the ByteArray."

    ^connection ask: 3 handle: handle last: 0 with: #[].!

write: bytes
    "Write a String or ByteArray, and wait until the device has taken it."

    connection ask: 4 handle: handle last: 0 with: bytes.!

writeWithoutAnswer: bytes
    "Write a String or ByteArray, and do not wait. It has to fit into a packet: see BluetoothConnection
    packetSize."

    connection send: bytes to: handle.!

whenNotified: aBlock
    "Have the device send new values, and evaluate aBlock with the ByteArray for each. nil ends that."

    | items descriptor bytes |
    bytes := aBlock isNil ifTrue: [#[0 0]] ifFalse: [(self canBe: #notify) ifTrue: [#[1 0]] ifFalse: [#[2 0]]].
    items := connection itemsFor: 2 from: handle last: last.
    descriptor := items select: [:each | (each at: 5) = #[2 16r29]].
    descriptor isEmpty ifTrue: [^DeviceError signal: 'the device does not tell about this value'].
    notifyBlock := aBlock.
    connection ask: 4 handle: (descriptor first at: 3) last: 0 with: bytes.! !

!RemoteCharacteristic methodsFor: 'private'!
notifiedOf: bytes

    | block |
    block := notifyBlock.
    block isNil ifFalse: [connection bluetooth later: [block cull: bytes]].!

limitLast: lastHandle

    last := lastHandle.! !
