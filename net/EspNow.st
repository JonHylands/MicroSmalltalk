"Sends short messages from one ESP32 to another, without a network. All of them have to be on the same
channel:

    wifi := WiFi new beStation; channel: 6; yourself.
    radio := EspNow new.
    radio sendToAll: 'hello'.
    message := radio receive.

A board has to be added before a message can be sent to it alone. Those say whether they have arrived,
and are sent again a few times if not. A message has 1 to 250 bytes. If the board has joined a network,
the channel is the one of that network. One EspNow is enough.

Instance variables:
    arrived      A Semaphore that is signaled when there is a new message.
    sent         A Semaphore that is signaled when it is known what became of the last one sent.
    sending      A Semaphore that lets one process send at a time.
    lostCount    How many messages were lost because nobody received them in time. There is room for 16."!

Object subclass: #EspNow
    instanceVariableNames: 'arrived sent sending lostCount'!

!EspNow class methodsFor: 'instance creation'!
new
    "Begin to receive. The WiFi has to be on."

    ^super new initialize; yourself.! !

!EspNow methodsFor: 'initialization'!
initialize

    arrived := Semaphore new.
    sent := Semaphore new.
    sending := Semaphore forMutualExclusion.
    lostCount := 0.
    Smalltalk espNowArrived: arrived sent: sent.
    self addBoard: self everybody.! !

!EspNow methodsFor: 'closing'!
close
    "Stop. Nothing is received any more."

    Smalltalk espNowArrived: nil sent: nil.! !

!EspNow methodsFor: 'accessing'!
everybody
    "Answer the address that means all boards."

    ^#[255 255 255 255 255 255].!

lostCount

    ^lostCount.! !

!EspNow methodsFor: 'boards'!
addBoard: address
    "Make it possible to send to a board. address has the six bytes that WiFi macAddress answers there."

    self addBoard: address key: nil.!

addBoard: address key: key
    "Encrypt what is exchanged with a board. key has 16 bytes, which have to be the same there."

    Smalltalk espNowPeer: address key: key add: true.!

removeBoard: address

    Smalltalk espNowPeer: address key: nil add: false.! !

!EspNow methodsFor: 'sending'!
send: bytes to: address
    "Send a String or ByteArray to a board that was added. Answer whether it has arrived there. This
    waits a few milliseconds for that."

    ^sending critical: [ | answer |
        Smalltalk espNowSend: bytes to: address.
        [(answer := Smalltalk espNowSent) isNil] whileTrue: [sent wait].
        answer].!

sendToAll: bytes
    "Send a String or ByteArray to all boards that can hear it. Nobody knows whether it arrives."

    self send: bytes to: self everybody.! !

!EspNow methodsFor: 'receiving'!
receive
    "Answer the next EspNowMessage, and wait for it."

    | message |
    [(message := self receiveNow) isNil] whileTrue: [arrived wait].
    ^message.!

receiveNow
    "Answer the next EspNowMessage, or nil if there is none. This does not wait."

    | message |
    message := Smalltalk espNowReceive.
    message isNil ifTrue: [^nil].
    lostCount := lostCount + (message at: 5).
    ^EspNowMessage from: message.! !
