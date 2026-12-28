Object subclass: #Main
    instanceVariableNames: ''!

Smalltalk at: #Bus put: nil!

!Main class methodsFor: 'startup'!
start
    Bus := FakeI2C new!

far: registers
    "Fill in what a VL53L1X has, measuring 700 mm"
    registers at: 16r31 + 1 put: 1; at: 16rE5 + 1 put: 3; at: 16r10F + 1 put: 16rEA; at: 16r110 + 1 put: 16rCC.
    registers at: 16rDE + 1 put: 2; at: 16rDF + 1 put: 88.
    registers at: 16r89 + 1 put: 9; unsignedShortAt: 16r96 + 1 put: 700 bigEndian: true!

near: registers
    "and a VL6180X, 45 mm"
    registers at: 1 put: 16rB4; at: 16r4F + 1 put: 4; at: 16r62 + 1 put: 45! !
