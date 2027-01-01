"For tests: an I2C bus with a pin expander at 16r20, the touch part of an SPD2010 at 16r53, and an FT3168.

Instance variables:
    registers    The four bytes of the pin expander.
    asked        The register that the next read of the touch panel is from.
    state        What the touch panel says of itself.
    report       The bytes about the fingers, or nil if there is nothing new.
    log          What was sent to the touch panel, except for the registers to read."!

Object subclass: #FakeTouch
    instanceVariableNames: 'registers asked state report log'!

!FakeTouch class methodsFor: 'instance creation'!
new

    ^super new initialize; yourself.! !

!FakeTouch methodsFor: 'initialization'!
initialize

    registers := {0. 16rFF. 0. 16rFF}.
    state := 16r40.
    log := #().! !

!FakeTouch methodsFor: 'testing'!
log

    ^log.!

registers

    ^registers.!

report: bytes

    report := bytes.! !

!FakeTouch methodsFor: 'bus'!
byteFrom: address register: register

    ^registers at: register + 1.!

byte: byte to: address register: register

    registers at: register + 1 put: byte.!

write: bytes to: address
    "It goes from its start program to its processor, and then to reporting."

    bytes size = 2 ifTrue: [
        asked := bytes at: 1.
        ^self].
    log := log , {bytes at: 1}.
    (bytes at: 1) = 4 ifTrue: [state := 16r20].
    (bytes at: 1) = 16r46 ifTrue: [state := 8].
    (bytes at: 1) = 2 ifTrue: [report := nil].!

read: count from: address register: register
    "Only an FT3168 is read like this."

    ^report.!

read: count from: address

    | answer |
    asked = 16r20 ifTrue: [
        answer := ByteArray new: 4.
        answer at: 2 put: state.
        report ifNotNil: [answer at: 1 put: 1; at: 3 put: report size].
        ^answer].
    asked = 16rFC ifTrue: [^#[0 0 0 0 0 16r82 0 0]].
    ^report.! !
