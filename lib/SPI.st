"A device on an SPI bus. Several devices can share the clock and data pins. Each has its own SPI
object, and its own select pin, which tells it that the bus is talking to it: the pin is low during
a transfer to that device, and high otherwise. Data sheets call it CS, for chip select, or SS.

Instance variables:
    connection    An Array with the clock pin, the pin for what is sent (mosi), the pin for what is
                  received (miso), the frequency in hertz and the mode. A data pin that is not used
                  is nil. For a device with four data lines the second is an Array with all four, the
                  lowest bit first, and the third is nil.
    selectPin     The Pin that selects the device, or nil if that is done elsewhere.
    isSelected    Whether selectPin is low now, because a transfer or during: is under way."!

Object subclass: #SPI
    instanceVariableNames: 'connection selectPin isSelected'!

!SPI class methodsFor: 'instance creation'!
sck: clockPin mosi: outPin miso: inPin selectPin: aPin
    "Answer a device at 1 MHz in mode 0, which most devices can do."

    ^self sck: clockPin mosi: outPin miso: inPin selectPin: aPin frequency: 1000000 mode: 0.!

sck: clockPin mosi: outPin miso: inPin selectPin: aPin frequency: hertz mode: mode
    "Answer a device with these pins. aPin can be nil if you select the device yourself. The frequency
    may come out lower. The mode, from 0 to 3, is in the data sheet of the device: it says at which
    level the clock rests, and on which of its edges the data is read."

    ^self new
        initialize: {clockPin. outPin. inPin. hertz. mode} selectPin: aPin;
        yourself.! !

!SPI class methodsFor: 'instance creation'!
sck: clockPin data: fourPins selectPin: aPin frequency: hertz mode: mode
    "Answer a device with four data lines, such as many displays with QSPI. fourPins is an Array, with the pin
    for the lowest bit first. write: sends on that one alone, and writeQuad: on all of them. Nothing can be
    received. Only the ESP32-S3 can do this."

    ^self new
        initialize: {clockPin. fourPins. nil. hertz. mode} selectPin: aPin;
        yourself.! !

!SPI methodsFor: 'initialization'!
initialize: anArray selectPin: aPin
    "Keep the pins, frequency and mode, which are given to the hardware with each transfer. Leave
    the device not selected."

    connection := anArray.
    isSelected := false.
    aPin isNil ifFalse: [selectPin := (Pin output: aPin) high; yourself].! !

!SPI methodsFor: 'transfers'!
transfer: bytes
    "Send a ByteArray, and answer one of the same size with what the device sent at the same
    time."

    ^self during: [Smalltalk spi: connection send: bytes receive: true].!

write: bytes
    "Send a ByteArray, and ignore what the device sends."

    self during: [Smalltalk spi: connection send: bytes receive: false].!

writeQuad: bytes
    "Send a ByteArray on four data lines at once."

    self writeQuad: bytes from: 1 to: bytes size.!

writeQuad: bytes from: first to: last
    "The same with a part of a ByteArray, without making a copy of it."

    self during: [Smalltalk spi: connection sendQuad: bytes from: first to: last].!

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

    (selectPin isNil or: [isSelected]) ifTrue: [^aBlock value].

    "Send nothing, to set up the bus. Otherwise the clock could change the level at which it rests
    while the device listens."
    Smalltalk spi: connection send: 0 receive: false.
    isSelected := true.
    selectPin low.
    ^aBlock ensure: [
        selectPin high.
        isSelected := false].! !
