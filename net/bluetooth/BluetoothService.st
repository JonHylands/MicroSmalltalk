"Something that this board offers over Bluetooth: a group of values, its characteristics.

    battery := BluetoothService id: 16r180F.
    level := battery add: 16r2A19 for: #(read notify).

Instance variables:
    id                 A ByteArray: see BluetoothId.
    characteristics    An Array with a BluetoothCharacteristic for each value."!

Object subclass: #BluetoothService
    instanceVariableNames: 'id characteristics'!

!BluetoothService class methodsFor: 'instance creation'!
id: anId

    ^self new initialize: anId; yourself.! !

!BluetoothService methodsFor: 'initialization'!
initialize: anId

    id := BluetoothId from: anId.
    characteristics := #().! !

!BluetoothService methodsFor: 'accessing'!
id

    ^id.!

characteristics

    ^characteristics.!

add: anId for: uses
    "Add a value, and answer its BluetoothCharacteristic. uses has what others can do with it: #read,
    #write, #writeWithoutAnswer, #notify and #indicate, which is notify with an answer. This has to be
    done before Bluetooth starts."

    | new |
    new := BluetoothCharacteristic id: anId for: uses.
    characteristics := characteristics , {new}.
    ^new.! !

!BluetoothService methodsFor: 'describing'!
description
    "Answer an Array for Smalltalk bluetoothStart:services:signal:."

    ^{id. characteristics collect: [:each | each description]}.! !
