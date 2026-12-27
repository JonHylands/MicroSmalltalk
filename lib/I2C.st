"Devices on two wires, SCL and SDA, each with an address from 8 to 119. Any two
pins will do. The wires need pull-up resistors, which most sensor boards have."!

Object subclass: #I2C
    instanceVariableNames: 'connection'!

!I2C class methodsFor: 'instance creation'!
scl: clockPin sda: dataPin
    ^self scl: clockPin sda: dataPin frequency: 400000!

scl: clockPin sda: dataPin frequency: hertz
    ^self new setConnection: {clockPin. dataPin. hertz}! !

!I2C methodsFor: 'initialization'!
setConnection: anArray
    connection := anArray! !

!I2C methodsFor: 'finding devices'!
isThere: address
    ^Smalltalk i2c: connection isThere: address!

scan
    "The addresses that answer."
    | found |
    found := #().
    8 to: 119 do: [:each | (self isThere: each) ifTrue: [found := found , {each}]].
    ^found! !

!I2C methodsFor: 'registers'!
read: count from: address register: register
    "That many bytes from this register on."
    ^Smalltalk i2c: connection address: address register: register write: nil read: count!

byteFrom: address register: register
    ^(self read: 1 from: address register: register) at: 1!

write: bytes to: address register: register
    Smalltalk i2c: connection address: address register: register write: bytes read: 0!

byte: byte to: address register: register
    self write: (ByteArray with: byte) to: address register: register! !

!I2C methodsFor: 'plain transfers'!
read: count from: address
    ^Smalltalk i2c: connection address: address register: nil write: nil read: count!

write: bytes to: address
    Smalltalk i2c: connection address: address register: nil write: bytes read: 0! !
