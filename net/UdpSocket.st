"Sends and receives single packets, which may get lost:

    socket := UdpSocket port: 5000.
    socket send: 'hello' to: '192.168.1.20' port: 5000.
    packet := socket receive.

The address 255.255.255.255 is everybody in the network. A packet can have up to about 1400 bytes."!

NetworkSocket subclass: #UdpSocket
    instanceVariableNames: ''!

!UdpSocket class methodsFor: 'instance creation'!
new
    "Answer a socket that uses any free port."

    ^self port: 0.!

port: port
    "Answer a socket that receives what is sent to this port."

    ^super new initialize: {2. nil. port}; yourself.!

group: address port: port
    "Answer a socket that also receives what is sent to a group (multicast), such as '239.1.2.3'."

    ^super new initialize: {2. 'group ' , address. port}; yourself.! !

!UdpSocket methodsFor: 'sending'!
send: bytes to: address port: port
    "Send a String or ByteArray to an address: see Socket addressOf: for that of a name."

    | start |
    start := Smalltalk milliseconds.
    [Smalltalk socket: self number send: bytes to: address port: port] whileFalse: [self wait: writable since: start].! !

!UdpSocket methodsFor: 'receiving'!
receive
    "Answer the next UdpPacket, and wait for it. It is a DeviceError if that takes longer than timeout,
    which is nil at first: for ever."

    | start packet |
    start := Smalltalk milliseconds.
    [(packet := self receiveNow) isNil] whileTrue: [self wait: readable since: start].
    ^packet.!

receiveNow
    "Answer the next UdpPacket, or nil if there is none. This does not wait."

    ^(Smalltalk socketReceive: self number) ifNotNil: [:it | UdpPacket from: it].! !
