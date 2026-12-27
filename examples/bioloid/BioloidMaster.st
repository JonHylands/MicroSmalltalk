"The side of a Bioloid bus that asks. What goes wrong is a DeviceError."!

Object subclass: #BioloidMaster
    instanceVariableNames: 'uart timeout'!

!BioloidMaster class methodsFor: 'instance creation'!
on: aUART
    ^self new setUART: aUART! !

!BioloidMaster methodsFor: 'initialization'!
setUART: aUART
    uart := aUART.
    timeout := 30!

timeout: milliseconds
    timeout := milliseconds! !

!BioloidMaster methodsFor: 'bus'!
ping: id
    "Answer whether it is there."
    ^[self ask: id code: 1 parameters: #[]. true] on: DeviceError do: [:e | false]!

read: count from: address of: id
    ^self ask: id code: 2 parameters: (ByteArray with: address) , (ByteArray with: count)!

write: aByteArray to: address of: id
    self ask: id code: 3 parameters: (ByteArray with: address) , aByteArray! !

!BioloidMaster methodsFor: 'private'!
ask: id code: aCode parameters: aByteArray
    | packet |
    uart read. "what is left of earlier answers"
    uart write: (BioloidPacket id: id code: aCode parameters: aByteArray) asByteArray.
    (uart waitFor: 6 upTo: timeout) ifFalse: [^DeviceError signal: 'no answer from device ' , id printString].
    packet := BioloidPacket readFrom: uart.
    (packet isNil or: [packet id ~= id]) ifTrue: [^DeviceError signal: 'damaged answer from device ' , id printString].
    packet code = 0 ifFalse: [^DeviceError signal: 'device ' , id printString , ' reports error ' , packet code printString].
    ^packet parameters! !
