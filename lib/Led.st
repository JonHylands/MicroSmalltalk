Led comment: 'The light on the board: the pin led in its table, or else the color LED neopixel, which may get its power from the pin neopixelPower.'!

Object subclass: #Led
    instanceVariableNames: 'pin pixel isOn'!

!Led class methodsFor: 'instance creation'!
new
    ^super new initialize! !

!Led methodsFor: 'initialization'!
initialize
    (Board includes: #led)
        ifTrue: [pin := Pin output: #led]
        ifFalse: [
            (Board includes: #neopixel) ifFalse: [^self error: 'the table of this board has no led or neopixel'].
            (Board includes: #neopixelPower) ifTrue: [(Pin output: #neopixelPower) high].
            pixel := NeoPixel pin: #neopixel].
    self off! !

!Led methodsFor: 'switching'!
on
    self value: true!

off
    self value: false!

toggle
    self value: isOn not!

isOn
    ^isOn!

value: aBoolean
    "Some are on if the pin is low: ledOn in the table."
    isOn := aBoolean.
    pin isNil
        ifTrue: [aBoolean ifTrue: [pixel red: 0 green: 0 blue: 20] ifFalse: [pixel off]]
        ifFalse: [pin value: aBoolean == ((Board at: #ledOn ifAbsent: ['high']) = 'high')]! !
