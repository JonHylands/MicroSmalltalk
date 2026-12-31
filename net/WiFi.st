"The WiFi of the board. It can join a network, be one for others, or both:

    wifi := WiFi new.
    wifi join: 'home' password: 'secret99'.
    wifi address

Once it has joined a network it does so again by itself whenever the connection is lost. Do not write
passwords into programs that others see: Settings can keep them. One WiFi is enough.

Instance variables:
    isStation    Whether it can join networks.
    isHost       Whether it is a network itself.
    changed      A Semaphore that is signaled when it connects, loses the connection, and so on."!

Object subclass: #WiFi
    instanceVariableNames: 'isStation isHost changed'!

!WiFi class methodsFor: 'instance creation'!
new

    ^super new initialize; yourself.! !

!WiFi methodsFor: 'initialization'!
initialize

    isStation := false.
    isHost := false.
    changed := Semaphore new.! !

!WiFi methodsFor: 'joining a network'!
join: name password: password
    "Join a network, and wait until that is done. password is nil if it needs none. It is a DeviceError
    if there is no connection after 20 seconds, but it goes on trying: see leave."

    self startToJoin: name password: password.
    self waitUntilConnected: 20 seconds.!

startToJoin: name password: password
    "Begin to join a network, and do not wait. See isConnected."

    self beStation.
    Smalltalk wifiJoin: name password: password.!

waitUntilConnected: milliseconds
    "Wait for the connection, but no longer than that. It is a DeviceError if there is none by then."

    | start |
    start := Smalltalk milliseconds.
    [self isConnected] whileFalse: [
        (Smalltalk millisecondsSince: start) > milliseconds ifTrue: [
            ^DeviceError signal: 'no connection: ' , (self problem ifNil: ['the network does not answer'])].
        Smalltalk wait: 20].!

address: address mask: mask gateway: gateway nameServer: nameServer
    "Always use this address, from the next network that is joined on, and do not ask the network for one:
    wifi address: '192.168.1.20' mask: '255.255.255.0' gateway: '192.168.1.1' nameServer: '192.168.1.1'."

    self beStation.
    Smalltalk wifiFixAddress: {address. mask. gateway. nameServer}.!

leave
    "Leave the network, and do not join it again."

    Smalltalk wifiLeave.! !

!WiFi methodsFor: 'being a network'!
host: name password: password
    "Be a network with this name on channel 6. password has 8 characters or more, or is nil if anybody may
    join."

    self host: name password: password channel: 6.!

host: name password: password channel: channel
    "Be a network with this name. If the board also joins another network, that one decides on the
    channel."

    isHost := true.
    self setMode.
    Smalltalk wifiHost: name password: password channel: channel.!

stopHosting
    "Be no network any more."

    isHost := false.
    self setMode.! !

!WiFi methodsFor: 'switching'!
beStation
    "Switch the radio on without joining anything. That is enough for networks and for EspNow."

    isStation := true.
    self setMode.!

off
    "Switch the radio off. That also ends EspNow."

    isStation := false.
    isHost := false.
    self setMode.!

channel: channel
    "Use a channel from 1 to 11. This is for EspNow, while no network is joined."

    Smalltalk wifiChannel: channel.! !

!WiFi methodsFor: 'testing'!
isConnected
    "Answer whether it has joined a network and has an address there."

    ^self state == #connected.! !

!WiFi methodsFor: 'accessing'!
state
    "Answer #off, #idle, #connecting or #connected."

    ^Smalltalk wifiState.!

problem
    "Answer a String that says why the last attempt to join failed, or nil."

    ^Smalltalk wifiProblem.!

networks
    "Look for networks, and answer an Array with a WiFiNetwork for each, the strongest first. This takes
    about two seconds. It is a DeviceError while the WiFi is connecting."

    | found |
    self beStation.
    Smalltalk wifiScan.
    [(found := Smalltalk wifiFound) isNil] whileTrue: [Smalltalk wait: 20].
    ^found collect: [:each | WiFiNetwork from: each].!

address
    "Answer the address in the network that was joined, as a String, or nil."

    ^self isConnected ifTrue: [self stationValue: 1].!

gateway
    "Answer the address of the router, or nil."

    ^self isConnected ifTrue: [self stationValue: 3].!

strength
    "Answer the strength of the signal in dBm, or nil if there is no connection."

    ^self isConnected ifTrue: [self stationValue: 8].!

macAddress
    "Answer a ByteArray with the six bytes by which this board is known to EspNow, or nil if it is off."

    ^(isStation or: [isHost]) ifTrue: [(Smalltalk wifiAddresses: isStation not) at: 5].!

channel
    "Answer the channel in use, or nil if it is off."

    ^(isStation or: [isHost]) ifTrue: [(Smalltalk wifiAddresses: isStation not) at: 6].!

hostAddress
    "Answer the address of this board in its own network, or nil if it is none."

    ^isHost ifTrue: [(Smalltalk wifiAddresses: true) at: 1].!

clients
    "Answer how many others have joined the network of this board."

    ^isHost ifTrue: [(Smalltalk wifiAddresses: true) at: 7] ifFalse: [0].! !

!WiFi methodsFor: 'watching'!
whenChanged: aBlock
    "Evaluate aBlock whenever something has changed, such as a connection that was lost or found again. It
    can take the WiFi as its argument. Answer the Process that does this; terminate ends it."

    | process |
    process := [[true] whileTrue: [
        changed wait.
        aBlock cull: self]] newProcess.
    process
        name: 'wifi';
        resume.
    ^process.! !

!WiFi methodsFor: 'private'!
setMode

    Smalltalk
        wifiMode: (isStation ifTrue: [1] ifFalse: [0]) + (isHost ifTrue: [2] ifFalse: [0])
        signal: changed.!

stationValue: index

    ^(Smalltalk wifiAddresses: false) at: index.! !
