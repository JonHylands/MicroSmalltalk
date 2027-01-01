"A speaker on a chip with I2S, such as the PCM5101 or MAX98357.

    speaker := Speaker clock: 48 frame: 38 data: 47.
    speaker play: (Sound tone: 880 for: 200).

It plays in the background. There can be one of them, and only on an ESP32-S3.

Instance variables:
    pins       An Array with the pins: clock (BCK), frame (LRCK or WS) and data (DIN).
    isOn       Whether the chip gets a clock.
    playing    An Array with the Sound that is being played, or nil. It is another one each time, since the same Sound may be played twice."!

Object subclass: #Speaker
    instanceVariableNames: 'pins isOn playing'!

!Speaker class methodsFor: 'instance creation'!
clock: aPin frame: anotherPin data: aThirdPin

    ^self new initialize: {aPin. anotherPin. aThirdPin}; yourself.! !

!Speaker methodsFor: 'initialization'!
initialize: anArray

    pins := anArray.
    isOn := false.! !

!Speaker methodsFor: 'testing'!
isPlaying
    "The chip still has the last quarter of a second when this is false."

    ^playing notNil.! !

!Speaker methodsFor: 'playing'!
play: aSound
    "Begin to play as soon as the other processes let it, and do not wait for the end. What is being played now ends within a quarter of a second."

    | this |
    self switchOn.
    this := {aSound}.
    playing := this.
    [self send: this] newProcess
        priority: 45; "drawing, which has 40, must not make gaps"
        resume.!

stop
    "End what is being played. The last quarter of a second is with the chip already."

    playing := nil.!

switchOff
    "Stop the clock of the chip, which saves power. The next sound starts it again."

    self stop.
    isOn ifTrue: [Smalltalk soundOn: nil].
    isOn := false.! !

!Speaker methodsFor: 'private'!
switchOn

    isOn ifTrue: [^self].
    Smalltalk soundOn: pins , {Sound rate}.
    isOn := true.!

send: this
    "Hand over as much as there is room for, again and again, until something else is played."

    | samples next |
    samples := (this at: 1) samples.
    next := 1.
    [playing == this and: [next < samples size]] whileTrue: [
        next := next + (Smalltalk sound: samples from: next).
        next < samples size ifTrue: [Smalltalk wait: 50]].
    playing == this ifTrue: [playing := nil].! !
