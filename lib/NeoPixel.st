"A string of WS2812 color LEDs on one pin. Set colors, then send show."!

Object subclass: #NeoPixel
    instanceVariableNames: 'pin bytes'!

!NeoPixel class methodsFor: 'instance creation'!
pin: aNumber
    ^self pin: aNumber count: 1!

pin: aNumber count: count
    ^self new setPin: aNumber count: count! !

!NeoPixel methodsFor: 'initialization'!
setPin: aNumber count: count
    pin := aNumber.
    bytes := ByteArray new: count * 3! !

!NeoPixel methodsFor: 'accessing'!
size
    ^bytes size // 3! !

!NeoPixel methodsFor: 'colors'!
at: index red: red green: green blue: blue
    | i |
    i := index - 1 * 3.
    bytes at: i + 1 put: green; at: i + 2 put: red; at: i + 3 put: blue!

red: red green: green blue: blue
    "All the same color, at once."
    1 to: self size do: [:i | self at: i red: red green: green blue: blue].
    self show!

off
    self red: 0 green: 0 blue: 0!

show
    Smalltalk neoPixels: pin put: bytes! !
