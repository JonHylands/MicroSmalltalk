"A device on an SPI bus. Several can share the clock and data pins; each has its
own SPI object and its own select pin. mosi or miso can be nil if not used."!

Object subclass: #SPI
    instanceVariableNames: 'connection select selected'!

!SPI class methodsFor: 'instance creation'!
sck: clockPin mosi: outPin miso: inPin select: selectPin
    ^self sck: clockPin mosi: outPin miso: inPin select: selectPin frequency: 1000000 mode: 0!

sck: clockPin mosi: outPin miso: inPin select: selectPin frequency: hertz mode: mode
    "selectPin can be nil if you do that yourself. The frequency may come out lower."
    ^self new setConnection: {clockPin. outPin. inPin. hertz. mode} select: selectPin! !

!SPI methodsFor: 'initialization'!
setConnection: anArray select: aPin
    connection := anArray.
    selected := false.
    aPin isNil ifFalse: [select := (Pin output: aPin) high; yourself]! !

!SPI methodsFor: 'transfers'!
transfer: bytes
    "Send these and answer the same number, received at the same time."
    ^self during: [Smalltalk spi: connection send: bytes receive: true]!

write: bytes
    self during: [Smalltalk spi: connection send: bytes receive: false]!

read: count
    "Zeros are sent meanwhile."
    ^self during: [Smalltalk spi: connection send: count receive: true]!

read: count after: bytes
    "The usual way to read a register: the device stays selected."
    ^self during: [self write: bytes. self read: count]!

during: aBlock
    "The device is selected until this is over, however many transfers that takes."
    (select isNil or: [selected]) ifTrue: [^aBlock value].
    "Without this the clock could change its idle level while the device listens."
    Smalltalk spi: connection send: 0 receive: false.
    selected := true.
    select low.
    ^aBlock ensure: [select high. selected := false]! !
