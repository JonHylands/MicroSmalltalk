"A packet of the Bioloid bus (Dynamixel protocol 1.0): 255 255, id, length, code, parameters
and a checksum. The code is an instruction, or in an answer an error, 0 if all is well."!

Object subclass: #BioloidPacket
    instanceVariableNames: 'id code parameters'!

!BioloidPacket class methodsFor: 'instance creation'!
id: anInteger code: aCode parameters: aByteArray
    ^self new setId: anInteger code: aCode parameters: aByteArray!

readFrom: aUART
    "Wait for the next one; nil if it is damaged or its end does not come. The id cannot be
    255, so any number of those can come before it."
    | id length rest |
    [aUART next = 255 and: [aUART next = 255]] whileFalse.
    [(id := aUART next) = 255] whileTrue.
    length := aUART next.
    length < 2 ifTrue: [^nil].
    (aUART waitFor: length upTo: 10 ms) ifFalse: [^nil].
    rest := aUART next: length.
    (id + length + (rest sumFrom: 1 to: length) bitAnd: 255) = 255 ifFalse: [^nil].
    ^self id: id code: (rest at: 1) parameters: (rest copyFrom: 2 to: length - 1)! !

!BioloidPacket methodsFor: 'initialization'!
setId: anInteger code: aCode parameters: aByteArray
    aByteArray size > 253 ifTrue: [^self error: 'a packet has room for 253 bytes'].
    id := anInteger.
    code := aCode.
    parameters := aByteArray! !

!BioloidPacket methodsFor: 'accessing'!
id
    ^id!

code
    ^code!

parameters
    ^parameters! !

!BioloidPacket methodsFor: 'converting'!
asByteArray
    | bytes n |
    n := parameters size.
    bytes := ByteArray new: n + 6.
    bytes at: 1 put: 255; at: 2 put: 255; at: 3 put: id; at: 4 put: n + 2; at: 5 put: code.
    bytes replaceFrom: 6 to: n + 5 with: parameters startingAt: 1.
    bytes at: n + 6 put: 255 - ((bytes sumFrom: 3 to: n + 5) bitAnd: 255).
    ^bytes! !
