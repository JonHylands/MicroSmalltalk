"The light on the board: the pin led in its table, or else the color LED neopixel, which may get
its power from the pin neopixelPower.

Instance variables:
    pin      The Pin of a plain light, or nil if the board has a color LED.
    pixel    The NeoPixel of a color LED, or nil if the board has a plain light.
    isOn     Whether the light is on."!

Object subclass: #Led
    instanceVariableNames: 'pin pixel isOn'!

!Led class methodsFor: 'instance creation'!
new
    "Answer the light on this board, switched off."

    ^super new initialize; yourself.! !

!Led methodsFor: 'initialization'!
initialize
    "Find out from the table of the board which kind of light it has, and switch it off."

    (Board includes: #led)
        ifTrue: [pin := Pin output: #led]
        ifFalse: [self initializePixel].
    self off.!

initializePixel
    "Use the color LED, and switch its power on if the board has a pin for that."

    (Board includes: #neopixel) ifFalse: [
        ^self error: 'the table of this board has no led or neopixel'].
    (Board includes: #neopixelPower) ifTrue: [(Pin output: #neopixelPower) high].
    pixel := NeoPixel pin: #neopixel.! !

!Led methodsFor: 'switching'!
on

    self value: true.!

off

    self value: false.!

toggle
    "Switch the light off if it is on, and on if it is off."

    self value: isOn not.!

isOn

    ^isOn.!

value: aBoolean
    "Switch the light on for true, and off for false. A color LED is a dim blue."

    isOn := aBoolean.
    pin isNil ifFalse: [^pin value: aBoolean == self isOnWhenHigh].
    aBoolean
        ifTrue: [pixel red: 0 green: 0 blue: 20]
        ifFalse: [pixel off].! !

!Led methodsFor: 'private'!
isOnWhenHigh
    "Answer whether the light is on when its pin is high. On some boards it is on when the pin is
    low; their table says so with ledOn."

    ^(Board at: #ledOn ifAbsent: ['high']) = 'high'.! !
