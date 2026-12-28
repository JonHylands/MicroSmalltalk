"An I2C bus: devices on two wires, SCL and SDA, each with an address from 8 to 119. Any two
pins will do. The wires need pull-up resistors, which most sensor boards have.

Nothing else runs during a transfer. If a device does not answer, or the wires do not work,
that is a DeviceError.

Instance variables:
    connection    An Array with the clock pin, the data pin and the frequency in hertz."!

Object subclass: #I2C
    instanceVariableNames: 'connection'!

!I2C class methodsFor: 'instance creation'!
scl: clockPin sda: dataPin
    "Answer a bus on these pins, at 400 kHz, which nearly all devices can do."

    ^self scl: clockPin sda: dataPin frequency: 400000.!

scl: clockPin sda: dataPin frequency: hertz
    "Answer a bus on these pins. Use 100000 for slow devices or long wires."

    ^self new initialize: {clockPin. dataPin. hertz}; yourself.! !

!I2C methodsFor: 'initialization'!
initialize: anArray
    "Keep the pins and the frequency. They are given to the hardware with each transfer."

    connection := anArray.! !

!I2C methodsFor: 'finding devices'!
hasDeviceAt: address
    "Answer whether a device on the bus answers to address. Only the address is sent, so this
    changes nothing in the device."

    ^Smalltalk i2c: connection hasDeviceAt: address.!

scan
    "Answer an Array with the addresses of all devices on the bus."

    | found |
    found := #().
    8 to: 119 do: [:address |
        (self hasDeviceAt: address) ifTrue: [found := found , {address}]].
    ^found.! !

!I2C methodsFor: 'registers'!
read: count from: address register: register
    "Answer a ByteArray with count bytes from the device at address, starting at one of its
    registers, from 0 to 255."

    ^Smalltalk i2c: connection address: address register: register write: nil read: count.!

byteFrom: address register: register
    "Answer what is in one register of the device at address, from 0 to 255."

    ^(self read: 1 from: address register: register) at: 1.!

write: bytes to: address register: register
    "Write a ByteArray to the device at address, starting at one of its registers, from 0 to
    255."

    Smalltalk i2c: connection address: address register: register write: bytes read: 0.!

byte: byte to: address register: register
    "Write one byte into a register of the device at address."

    self write: (ByteArray with: byte) to: address register: register.! !

!I2C methodsFor: 'plain transfers'!
read: count from: address
    "Answer a ByteArray with the next count bytes that the device at address sends. This is for
    devices without registers, or whose register numbers have two bytes: write those first."

    ^Smalltalk i2c: connection address: address register: nil write: nil read: count.!

write: bytes to: address
    "Send a ByteArray to the device at address, with no register number before it."

    Smalltalk i2c: connection address: address register: nil write: bytes read: 0.! !
