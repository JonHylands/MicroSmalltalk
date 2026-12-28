"From touching to about 10 cm, and up to 20 with luck."!

RangeSensor subclass: #VL6180X
    instanceVariableNames: ''!

!VL6180X methodsFor: 'reading'!
isValid
    "An error in the high bits, or 0. 12 and 14 are readings below 0, so it is very near."
    | error |
    error := status bitShift: -4.
    ^error = 0 or: [error = 12 or: [error = 14]]! !

!VL6180X methodsFor: 'private'!
isRightModel
    ^(self at: 0) = 16rB4!

addressRegister
    ^16r212!

setUp
    "Crawler's settings, and then what the maker says has to be written"
    self write: #(
        16r011 16r10  16r10A 16r30  16r03F 16r46  16r031 16rFF  16r040 16r63  16r02E 16r01
        16r01B 16r09  16r03E 16r0A  16r014 16r24  16r01C 16r32  16r02D 16r11  16r022 16r00
        16r023 16r7B  16r120 16r01).
    self write: #(
        16r207 16r01  16r208 16r01  16r096 16r00  16r097 16rFD  16r0E3 16r00  16r0E4 16r04
        16r0E5 16r02  16r0E6 16r01  16r0E7 16r03  16r0F5 16r02  16r0D9 16r05  16r0DB 16rCE
        16r0DC 16r03  16r0DD 16rF8  16r09F 16r00  16r0A3 16r3C  16r0B7 16r00  16r0BB 16r3C
        16r0B2 16r09  16r0CA 16r09  16r198 16r01  16r1B0 16r17  16r1AD 16r00  16r0FF 16r05
        16r100 16r05  16r199 16r05  16r1A6 16r1B  16r1AC 16r3E  16r1A7 16r1F  16r030 16r00)!

write: pairs
    1 to: pairs size by: 2 do: [:i | self at: (pairs at: i) put: (pairs at: i + 1)]!

startMeasuring
    self at: 16r15 put: 7; at: 16r18 put: 1!

isReady
    ^((self at: 16r4F) bitAnd: 7) = 4!

takeReading
    "It measures once each time it is told to."
    status := self at: 16r4D.
    reading := (status bitShift: -4) = 0 ifTrue: [self at: 16r62] ifFalse: [0].
    self startMeasuring! !
