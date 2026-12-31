"Another board, phone or sensor that Bluetooth has found.

Instance variables:
    address          A ByteArray with six bytes, and one for the kind of address.
    strength         Of the signal, in dBm.
    isConnectable    Whether it lets others connect.
    fields           A Dictionary with what it says about itself: ByteArrays, by the numbers of the standard."!

Object subclass: #BluetoothDevice
    instanceVariableNames: 'address strength isConnectable fields'!

!BluetoothDevice class methodsFor: 'instance creation'!
address: aByteArray
    "Answer a device whose address is known already."

    ^self new initialize: aByteArray; yourself.! !

!BluetoothDevice methodsFor: 'initialization'!
initialize: aByteArray

    address := aByteArray.
    isConnectable := true.
    fields := Dictionary new.! !

!BluetoothDevice methodsFor: 'accessing'!
address

    ^address.!

strength
    "Answer the strength of the signal in dBm when it was last heard, or nil."

    ^strength.!

name
    "Answer the name as a String, or nil if it has not said it."

    | bytes |
    bytes := self fieldAt: 9.
    bytes isNil ifTrue: [bytes := self fieldAt: 8].
    ^bytes isNil ifFalse: [(String new: bytes size) replaceFrom: 1 to: bytes size with: bytes startingAt: 1; yourself].!

makerData
    "Answer the ByteArray that sensors often put their values in, or nil. The first two bytes are the number of the
    maker."

    ^self fieldAt: 255.!

fieldAt: number
    "Answer the ByteArray that the device sends under a number of the standard, or nil."

    ^fields at: number ifAbsent: [nil].! !

!BluetoothDevice methodsFor: 'testing'!
isConnectable

    ^isConnectable.!

offers: anId
    "Answer whether the device says that it has this service. Not all of them do."

    | id |
    id := BluetoothId from: anId.
    ^(id size = 2 ifTrue: [#(2 3)] ifFalse: [#(6 7)]) anySatisfy: [:number |
        self does: (self fieldAt: number) include: id].! !

!BluetoothDevice methodsFor: 'printing'!
printString

    ^(self name ifNil: ['a device']) , ' (' , strength printString , ' dBm)'.! !

!BluetoothDevice methodsFor: 'private'!
heardAt: dBm connectable: aBoolean saying: bytes
    "Take over what the device has just sent. What it sends if it is asked comes separately, so nothing is
    forgotten here. bytes has a length, a number, and so many bytes less one, again and again."

    | i size |
    strength := dBm.
    aBoolean ifTrue: [isConnectable := true].
    i := 1.
    [i < bytes size and: [(size := bytes at: i) > 0 and: [i + size <= bytes size]]] whileTrue: [
        fields at: (bytes at: i + 1) put: (bytes copyFrom: i + 2 to: i + size).
        i := i + size + 1].!

notConnectable

    isConnectable := false.!

does: bytes include: id
    "Answer whether id is one of those in bytes, which can be nil."

    bytes isNil ifTrue: [^false].
    1 to: bytes size - id size + 1 by: id size do: [:i |
        (bytes copyFrom: i to: i + id size - 1) = id ifTrue: [^true]].
    ^false.! !
