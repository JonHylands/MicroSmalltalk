"A device on an SPI bus. Several can share the clock and data pins; each has its own SPI object
and its own select pin, which is low while the bus talks to that device.

mosi is the pin for what is sent and miso for what is received. One of them can be nil if it is
not used."!

Object subclass: #SPI
    instanceVariableNames: 'connection select selected'!

!SPI class methodsFor: 'instance creation'!
sck: clockPin mosi: outPin miso: inPin select: selectPin
    "Answer a device at 1 MHz in mode 0, which most devices can do."

    ^self sck: clockPin mosi: outPin miso: inPin select: selectPin frequency: 1000000 mode: 0.!

sck: clockPin mosi: outPin miso: inPin select: selectPin frequency: hertz mode: mode
    "Answer a device with these pins. selectPin can be nil if you do that yourself. The frequency
    may come out lower. The mode, from 0 to 3, is in the data sheet of the device: it says at which
    level the clock rests, and on which of its edges the data is read."

    ^self new
        initialize: {clockPin. outPin. inPin. hertz. mode} select: selectPin;
        yourself.! !

!SPI methodsFor: 'initialization'!
initialize: anArray select: aPin
    "Keep the pins, frequency and mode, which are given to the hardware with each transfer. Leave
    the device not selected."

    connection := anArray.
    selected := false.
    aPin isNil ifFalse: [select := (Pin output: aPin) high; yourself].! !

!SPI methodsFor: 'transfers'!
transfer: bytes
    "Send a ByteArray, and answer one of the same size with what the device sent at the same
    time."

    ^self during: [Smalltalk spi: connection send: bytes receive: true].!

write: bytes
    "Send a ByteArray, and ignore what the device sends."

    self during: [Smalltalk spi: connection send: bytes receive: false].!

read: count
    "Answer a ByteArray with count bytes from the device. Zeros are sent meanwhile."

    ^self during: [Smalltalk spi: connection send: count receive: true].!

read: count after: bytes
    "Send a ByteArray, and then answer count bytes from the device, which stays selected in
    between. This is the usual way to read a register."

    ^self during: [
        self write: bytes.
        self read: count].!

during: aBlock
    "Keep the device selected while aBlock is evaluated, however many transfers that takes, and
    answer the value of aBlock."

    (select isNil or: [selected]) ifTrue: [^aBlock value].

    "Send nothing, to set up the bus. Otherwise the clock could change the level at which it rests
    while the device listens."
    Smalltalk spi: connection send: 0 receive: false.
    selected := true.
    select low.
    ^aBlock ensure: [
        select high.
        selected := false].! !
