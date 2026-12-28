"Up to 1.3 m, or 4 m in the dark with long."!

RangeSensor subclass: #VL53L1X
    instanceVariableNames: 'isLong budget period'!

!VL53L1X methodsFor: 'initialization'!
setI2C: anI2C address: anInteger shutdown: aPin
    super setI2C: anI2C address: anInteger shutdown: aPin.
    self short; budget: 20 period: 25!

short
    "Up to 1.3 m, and better in sunlight. Before start, like the others here."
    isLong := false!

long
    isLong := true!

budget: ms period: anInteger
    "How long to measure (20, 33, 50, 100, 200 or 500 ms), and how often. Longer is steadier.
    The period cannot be shorter than the budget."
    (self timeouts indexOf: ms) \\ 5 = 1 ifFalse: [^self error: 'no such budget'].
    budget := ms.
    period := anInteger max: ms! !

!VL53L1X methodsFor: 'reading'!
isValid
    "9: all is well. 8: it is very near."
    ^status = 9 or: [status = 8]! !

!VL53L1X methodsFor: 'private'!
isRightModel
    ^(self read: 2 from: 16r10F) = #[16rEA 16rCC]!

addressRegister
    ^1!

setUp
    "The first measurement calibrates; later ones start from that."
    self waitFor: [(self at: 16rE5) = 3].
    self at: 16r87 put: 0.
    self at: 16r2D putAll: self defaults.
    self at: 16r87 put: 16r40.
    self waitFor: [self isReady].
    self at: 16r86 put: 1; at: 16r87 put: 0; at: 8 put: 9; at: 16rB put: 0.
    self setRange; setTimes!

setRange
    isLong
        ifTrue: [self at: 16r4B put: 16rA; at: 16r60 put: 16rF; at: 16r63 put: 16rD;
            at: 16r69 put: 16rB8; at: 16r78 putWord: 16r0F0D; at: 16r7A putWord: 16r0E0E]
        ifFalse: [self at: 16r4B put: 16r14; at: 16r60 put: 7; at: 16r63 put: 5;
            at: 16r69 put: 16r38; at: 16r78 putWord: 16r0705; at: 16r7A putWord: 16r0606]!

setTimes
    | i clock ticks |
    i := (self timeouts indexOf: budget) + (isLong ifTrue: [3] ifFalse: [1]).
    self at: 16r5E putWord: (self timeouts at: i); at: 16r61 putWord: (self timeouts at: i + 1).
    clock := ((self read: 2 from: 16rDE) unsignedShortAt: 1 bigEndian: true) bitAnd: 1023.
    ticks := clock * period * 43 // 40.
    self at: 16r6C putWord: (ticks bitShift: -16); at: 16r6E putWord: (ticks bitAnd: 65535)!

startMeasuring
    self at: 16r86 put: 1; at: 16r87 put: 16r40!

isReady
    ^((self at: 16r31) bitAnd: 1) = 1!

takeReading
    | bytes |
    bytes := self read: 15 from: 16r89.
    self at: 16r86 put: 1.
    status := (bytes at: 1) bitAnd: 31.
    reading := bytes unsignedShortAt: 14 bigEndian: true!

waitFor: aBlock
    200 timesRepeat: [
        aBlock value ifTrue: [^self].
        Smalltalk wait: 5].
    DeviceError signal: 'the VL53L1X does not get ready'!

timeouts
    "Budget in ms, and two settings each for short and long, from the maker's driver"
    ^#(20 16r51 16r6E 16r1E 16r22  33 16rD6 16r6E 16r60 16r6E  50 16r1AE 16r1E8 16rAD 16rC6
       100 16r2E1 16r388 16r1CC 16r1EA  200 16r3E1 16r496 16r2D9 16r2F8  500 16r591 16r5C1 16r48F 16r4A4)!

defaults
    "For the registers from 16r2D on, from the maker's driver"
    ^#[0 1 1 1 2 0 2 8 0 8 16 1 1 0 0 0 0 255 0 15 0 0 0 0 0 32 11 0 0 2 10 33 0 0 5 0 0 0 0 200
       0 0 56 255 1 0 8 0 0 1 219 15 1 241 13 1 104 0 128 8 184 0 0 0 0 15 137 0 0 0 0 0 0 0 1 15
       13 14 14 0 0 2 199 255 155 0 0 0 1 0 0]! !
