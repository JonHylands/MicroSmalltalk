"One device on a Bioloid bus. It answers whoever asks, in a process of its own, from a
control table of bytes. Addresses begin at 0, and the numbers in the table are little-endian."!

Object subclass: #BioloidDevice
    instanceVariableNames: 'uart id table writable readers writers written reading process packets errors'!

!BioloidDevice class methodsFor: 'instance creation'!
on: aUART id: anInteger size: bytes
    "Say start when the table is filled."
    ^self new setUART: aUART id: anInteger size: bytes! !

!BioloidDevice methodsFor: 'initialization'!
setUART: aUART id: anInteger size: bytes
    uart := aUART.
    id := anInteger.
    table := ByteArray new: bytes.
    writable := ByteArray new: bytes.
    readers := writers := #().
    packets := errors := 0!

allowWriting: address to: last
    "The bus can only read the others."
    address to: last do: [:i | writable at: i + 1 put: 1]!

beforeRead: aBlock
    "To put something into the table that has to be up to date"
    reading := aBlock!

onWrite: aBlock
    "After the bus has changed the table: aBlock value: address value: count"
    written := aBlock!

read: address with: aBlock
    "Instead of from the table. aBlock takes the number of bytes that are wanted, and
    answers that many, or nil if that is not possible."
    readers := readers , {address. aBlock}!

write: address with: aBlock
    "aBlock takes the bytes, and answers whether there was room for them."
    writers := writers , {address. aBlock}! !

!BioloidDevice methodsFor: 'running'!
start
    self stop.
    process := [[self answerNext] repeat] newProcess.
    process name: 'Bioloid'; priority: Processor userInterruptPriority; resume!

stop
    process isNil ifFalse: [process terminate].
    process := nil! !

!BioloidDevice methodsFor: 'accessing'!
packets
    "How many were for this device"
    ^packets!

errors
    "How many were damaged, or could not be answered because of an error here"
    ^errors! !

!BioloidDevice methodsFor: 'table'!
update: aBlock
    "Whatever aBlock changes, the bus sees all at once, as long as it does not wait. A Timer
    has the same priority as this device, so it does not need this."
    | me before |
    me := Processor activeProcess.
    before := me priority.
    me priority: (before max: Processor userInterruptPriority).
    ^aBlock ensure: [me priority: before]!

at: address
    ^table at: address + 1!

at: address put: aByte
    ^table at: address + 1 put: aByte!

signedAt: address
    "-128 to 127"
    | n |
    n := self at: address.
    ^n > 127 ifTrue: [n - 256] ifFalse: [n]!

shortAt: address
    ^table shortAt: address + 1 bigEndian: false!

shortAt: address put: anInteger
    "-32768 to 65535"
    table shortAt: address + 1 put: anInteger bigEndian: false!

longAt: address put: anInteger
    "Four bytes"
    table unsignedShortAt: address + 1 put: (anInteger bitAnd: 65535) bigEndian: false.
    table unsignedShortAt: address + 3 put: ((anInteger bitShift: -16) bitAnd: 65535) bigEndian: false! !

!BioloidDevice methodsFor: 'private'!
answerNext
    "An error in one of the blocks is shown, but the bus goes on."
    | packet |
    packet := BioloidPacket readFrom: uart.
    packet isNil ifTrue: [errors := errors + 1. ^self].
    packet id = id ifFalse: [^self].
    packets := packets + 1.
    [self answer: packet] on: Error do: [:e |
        errors := errors + 1.
        Transcript show: 'Bioloid: ' , e description; cr]!

answer: packet
    | code parameters |
    code := packet code.
    parameters := packet parameters.
    code = 1 ifTrue: [^self send: #[] error: 0].
    code = 2 ifTrue: [^self readWith: parameters].
    code = 3 ifTrue: [^self writeWith: parameters].
    self send: #[] error: 16r40 "no such instruction"!

send: aByteArray error: aCode
    uart write: (BioloidPacket id: id code: aCode parameters: aByteArray) asByteArray!

readWith: parameters
    | address count block bytes |
    parameters size = 2 ifFalse: [^self outOfRange].
    address := parameters at: 1.
    count := parameters at: 2.
    count = 0 ifTrue: [^self outOfRange].
    reading isNil ifFalse: [reading value].
    block := self blockAt: address in: readers.
    bytes := block isNil
        ifTrue: [address + count > table size ifFalse: [table copyFrom: address + 1 to: address + count]]
        ifFalse: [block value: count].
    bytes isNil ifTrue: [^self outOfRange].
    self send: bytes error: 0!

writeWith: parameters
    | address count block |
    count := parameters size - 1.
    count < 1 ifTrue: [^self outOfRange].
    address := parameters at: 1.
    block := self blockAt: address in: writers.
    block isNil ifFalse: [
        ^self send: #[] error: ((block value: (parameters copyFrom: 2 to: count + 1)) ifTrue: [0] ifFalse: [16r20])].
    (address + count <= table size and: [(writable sumFrom: address + 1 to: address + count) = count])
        ifFalse: [^self outOfRange].
    table replaceFrom: address + 1 to: address + count with: parameters startingAt: 2.
    self send: #[] error: 0.
    written isNil ifFalse: [written value: address value: count]!

outOfRange
    self send: #[] error: 16r08!

blockAt: address in: pairs
    1 to: pairs size by: 2 do: [:i | (pairs at: i) = address ifTrue: [^pairs at: i + 1]].
    ^nil! !
