"For tests: a bus with an SSD1306 on it. Its memory is 132 columns wide, as that of an SH1106."!

Object subclass: #FakeI2C
    instanceVariableNames: 'memory page column isOn'!

!FakeI2C methodsFor: 'bus'!
write: bytes to: address register: register
    | command |
    address = 16r3C ifFalse: [^DeviceError signal: 'no answer'].
    memory isNil ifTrue: [memory := ByteArray new: 132 * 8. page := column := 0. isOn := false].
    register = 16r40 ifTrue: [
        memory replaceFrom: page * 132 + column + 1 to: page * 132 + column + bytes size with: bytes startingAt: 1.
        ^self].
    command := bytes at: 1.
    (command between: 16rB0 and: 16rB7) ifTrue: [
        page := command - 16rB0.
        column := (bytes at: 2) + ((bytes at: 3) - 16 * 16)].
    command = 16rAF ifTrue: [isOn := true].
    command = 16rAE ifTrue: [isOn := false]!

isOn
    ^isOn!

show: lines from: first width: width
    "Print what would be visible, the pixels as # and ."
    0 to: lines - 1 do: [:y |
        | line |
        line := String new: width.
        0 to: width - 1 do: [:x |
            line at: x + 1 put: (((memory at: y // 8 * 132 + first + x + 1) bitAnd: (1 bitShift: y \\ 8)) > 0 ifTrue: [$#] ifFalse: [$.])].
        Transcript show: line; cr]! !
