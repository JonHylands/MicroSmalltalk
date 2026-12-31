"A value of this board that others can read, write, or be told about. Reading it does not need the
program: the firmware has a copy.

Instance variables:
    id             A ByteArray: see BluetoothId.
    flags          What others can do with it, as Bluetooth writes it.
    bluetooth      The Bluetooth that it belongs to, or nil before that has started.
    number         Which one it is there, from 0.
    value          A ByteArray or String.
    subscribers    An Array with the BluetoothConnections that want to be told.
    writeBlock     What to evaluate when somebody has written it, or nil."!

Object subclass: #BluetoothCharacteristic
    instanceVariableNames: 'id flags bluetooth number value subscribers writeBlock'!

!BluetoothCharacteristic class methodsFor: 'instance creation'!
id: anId for: uses

    ^self new initialize: anId for: uses; yourself.!

flagsFor: uses
    "Answer the number that Bluetooth has for these symbols."

    ^uses inject: 0 into: [:sum :each | | index |
        index := #(read writeWithoutAnswer write notify indicate) indexOf: each.
        index = 0 ifTrue: [^self error: each printString , ' is no use of a characteristic'].
        sum bitOr: (1 bitShift: index)].! !

!BluetoothCharacteristic methodsFor: 'initialization'!
initialize: anId for: uses

    id := BluetoothId from: anId.
    flags := BluetoothCharacteristic flagsFor: uses.
    value := #[].
    subscribers := #().! !

!BluetoothCharacteristic methodsFor: 'accessing'!
value
    "Answer the value, which is a ByteArray if somebody else has written it."

    ^value.!

value: bytes
    "Set the value, a String or ByteArray with up to 512 bytes, and tell those who want to know. They only
    get what fits into a packet: 20 bytes, or more if both ends can do that."

    value := bytes.
    bluetooth isNil ifTrue: [^self].
    Smalltalk bluetoothSet: number to: bytes.
    self hasSubscribers ifTrue: [self notify: bytes].!

whenWritten: aBlock
    "Evaluate aBlock whenever somebody has written the value. It can take the ByteArray, and the
    BluetoothConnection as well."

    writeBlock := aBlock.! !

!BluetoothCharacteristic methodsFor: 'testing'!
hasSubscribers
    "Answer whether anybody wants to be told about new values."

    ^subscribers notEmpty.! !

!BluetoothCharacteristic methodsFor: 'notifying'!
notify: bytes
    "Send bytes to all who want to be told, and leave the value as it is. A part that does not fit into a
    packet is left out."

    | room |
    subscribers do: [:each |
        room := each packetSize.
        each notify: number with: (bytes size > room ifTrue: [bytes copyFrom: 1 to: room] ifFalse: [bytes])].! !

!BluetoothCharacteristic methodsFor: 'private'!
description

    ^{id. flags}.!

startIn: aBluetooth number: anInteger
    "Take note that Bluetooth has started."

    bluetooth := aBluetooth.
    number := anInteger.
    subscribers := #().
    Smalltalk bluetoothSet: number to: value.!

stopped

    bluetooth := nil.
    subscribers := #().!

writtenBy: aConnection with: bytes

    value := bytes.
    writeBlock isNil ifTrue: [^self].
    bluetooth later: [writeBlock numArgs = 2
        ifTrue: [writeBlock value: bytes value: aConnection]
        ifFalse: [writeBlock cull: bytes]].!

subscribe: aConnection to: aBoolean

    subscribers := subscribers reject: [:each | each == aConnection].
    aBoolean ifTrue: [subscribers := subscribers , {aConnection}].! !
