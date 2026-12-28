"For tests: a bus with sensors that have 1024 registers and always have a measurement."!

Object subclass: #FakeI2C
    instanceVariableNames: 'sensors pointer log'!

!FakeI2C methodsFor: 'sensors'!
add: address power: aPin
    "It is there only while the pin is high, and forgets its address when it is not."
    sensors isNil ifTrue: [sensors := #()].
    sensors := sensors , {{address. ByteArray new: 1024. aPin}}!

registers: n
    ^(sensors at: n) at: 2!

addressOf: n
    ^(sensors at: n) at: 1!

log: anArray
    log := anArray!

log
    ^log! !

!FakeI2C methodsFor: 'bus'!
at: address
    | found |
    found := nil.
    sensors do: [:each | | pin |
        pin := each at: 3.
        (pin notNil and: [pin isLow])
            ifTrue: [each at: 1 put: 16r29]
            ifFalse: [(each at: 1) = address ifTrue: [
                found isNil ifFalse: [^self error: 'two with the same address'].
                found := each]]].
    ^found!

hasDeviceAt: address
    ^(self at: address) notNil!

write: bytes to: address
    | sensor register |
    sensor := self at: address.
    sensor isNil ifTrue: [^DeviceError signal: 'no answer'].
    pointer := register := bytes unsignedShortAt: 1 bigEndian: true.
    3 to: bytes size do: [:i |
        log isNil ifFalse: [log := log , {register. bytes at: i}].
        register = 16r31 ifFalse: [(sensor at: 2) at: register + 1 put: (bytes at: i)]. "only to be read"
        (register = 1 or: [register = 16r212]) ifTrue: [sensor at: 1 put: (bytes at: i)].
        register := register + 1]!

read: count from: address
    | sensor |
    sensor := self at: address.
    sensor isNil ifTrue: [^DeviceError signal: 'no answer'].
    ^(sensor at: 2) copyFrom: pointer + 1 to: pointer + count! !
