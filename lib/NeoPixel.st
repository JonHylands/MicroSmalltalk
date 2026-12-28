"A string of WS2812 color LEDs on one pin. Set the colors with at:red:green:blue:, and then send
show: until then, the LEDs do not change. Red, green and blue go from 0 to 255, which is very
bright.

Instance variables:
    pin      The number or name of the pin.
    bytes    The colors as they are sent: three bytes for each LED, green, red and blue."!

Object subclass: #NeoPixel
    instanceVariableNames: 'pin bytes'!

!NeoPixel class methodsFor: 'instance creation'!
pin: aPin
    "Answer a single LED."

    ^self pin: aPin count: 1.!

pin: aPin count: count
    "Answer a string of count LEDs. They do not change until show is sent."

    ^self new initialize: aPin count: count; yourself.! !

!NeoPixel methodsFor: 'initialization'!
initialize: aPin count: count
    "Begin with all colors off. Each LED takes three bytes."

    pin := aPin.
    bytes := ByteArray new: count * 3.! !

!NeoPixel methodsFor: 'accessing'!
size
    "Answer how many LEDs there are."

    ^bytes size // 3.! !

!NeoPixel methodsFor: 'colors'!
at: index red: red green: green blue: blue
    "Set the color of one LED, to be shown by the next show. The first one is 1. The LEDs take the
    colors in the order green, red, blue."

    | before |
    before := index - 1 * 3.
    bytes
        at: before + 1 put: green;
        at: before + 2 put: red;
        at: before + 3 put: blue.!

red: red green: green blue: blue
    "Set all LEDs to the same color, and show it."

    1 to: self size do: [:index | self at: index red: red green: green blue: blue].
    self show.!

off
    "Switch all LEDs off."

    self red: 0 green: 0 blue: 0.!

show
    "Send the colors to the LEDs."

    Smalltalk neoPixels: pin put: bytes.! !
