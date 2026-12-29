"An I2C bus: devices on two wires, SCL and SDA, each with an address from 8 to 119. Any two
pins will do. The wires need pull-up resistors, which most sensor boards have.

On an STM32F405 and an RP2040 the hardware does the transfers, if it can use the pins: the process that asks
waits, and others run meanwhile. Elsewhere nothing else runs during a transfer. If a device does
not answer, or the wires do not work, that is a DeviceError.

Instance variables:
    connection    An Array with the clock pin, the data pin and the frequency in hertz.
    turn          A Semaphore that lets one process at a time use the bus.
    ended         A Semaphore, which the hardware signals when a transfer has ended."!

Object subclass: #I2C
    instanceVariableNames: 'connection turn ended'!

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

    connection := anArray.
    turn := Semaphore forMutualExclusion.
    ended := Semaphore new.! !

!I2C methodsFor: 'finding devices'!
hasDeviceAt: address
    "Answer whether a device on the bus answers to address. Only the address is sent, so this
    changes nothing in the device."

    ^turn critical: [Smalltalk i2c: connection hasDeviceAt: address].!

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

    ^self transferTo: address register: register write: nil read: count.!

byteFrom: address register: register
    "Answer what is in one register of the device at address, from 0 to 255."

    ^(self read: 1 from: address register: register) at: 1.!

write: bytes to: address register: register
    "Write a ByteArray to the device at address, starting at one of its registers, from 0 to
    255."

    self transferTo: address register: register write: bytes read: 0.!

byte: byte to: address register: register
    "Write one byte into a register of the device at address."

    self write: (ByteArray with: byte) to: address register: register.! !

!I2C methodsFor: 'plain transfers'!
read: count from: address
    "Answer a ByteArray with the next count bytes that the device at address sends. This is for
    devices without registers, or whose register numbers have two bytes: write those first."

    ^self transferTo: address register: nil write: nil read: count.!

write: bytes to: address
    "Send a ByteArray to the device at address, with no register number before it."

    self transferTo: address register: nil write: bytes read: 0.! !

!I2C methodsFor: 'private'!
transferTo: address register: register write: bytes read: count
    "Send bytes, and then answer count bytes that the device sends. Let the hardware do this if it
    can. A process that is terminated here leaves it to its transfer, and the next one waits until
    that has ended."

    | request bus |
    request := {connection. address. register. bytes. count}.
    ^turn critical: [
        [(bus := Smalltalk i2cStart: request signal: ended) = false] whileTrue: [Smalltalk wait: 1].
        bus isNil
            ifTrue: [Smalltalk i2c: connection address: address register: register write: bytes read: count]
            ifFalse: [self finish: bus read: count]].!

finish: bus read: count
    "Wait until the transfer has ended, and answer what it has received. The semaphore may still
    have a signal from an earlier one, so that alone does not tell."

    | received |
    [(received := Smalltalk i2cFinish: bus read: count) isNil] whileTrue: [ended wait].
    ^received.! !
