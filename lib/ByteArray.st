!ByteArray methodsFor: 'numbers of two bytes'!
unsignedShortAt: index bigEndian: aBoolean
    "bigEndian: the first byte is the high one"
    | first second |
    first := self at: index.
    second := self at: index + 1.
    ^aBoolean ifTrue: [first * 256 + second] ifFalse: [second * 256 + first]!

shortAt: index bigEndian: aBoolean
    "-32768 to 32767"
    | n |
    n := self unsignedShortAt: index bigEndian: aBoolean.
    ^n > 32767 ifTrue: [n - 65536] ifFalse: [n]!

shortAt: index put: anInteger bigEndian: aBoolean
    "-32768 to 32767"
    self unsignedShortAt: index put: (anInteger < 0 ifTrue: [anInteger + 65536] ifFalse: [anInteger]) bigEndian: aBoolean!

unsignedShortAt: index put: anInteger bigEndian: aBoolean
    | high low |
    high := anInteger // 256.
    low := anInteger \\ 256.
    self at: index put: (aBoolean ifTrue: [high] ifFalse: [low]).
    self at: index + 1 put: (aBoolean ifTrue: [low] ifFalse: [high])! !
