"A dial on a round display. Paint on it with a finger; the dial comes back 3 seconds after that."!

Object subclass: #Main
    instanceVariableNames: ''!

Smalltalk at: #Round put: nil!
Smalltalk at: #TheDial put: nil!
Smalltalk at: #ThePainter put: nil!

!Main class methodsFor: 'startup'!
start

    Round := RoundBoard new.
    TheDial := Dial on: Round display.
    ThePainter := Painter on: Round display.
    TheDial drawSeconds: 0.
    Round start.
    ThePainter follow: Round touch.
    Timer every: 1 second do: [self showTime].!

showTime

    ThePainter isBusy ifTrue: [^self].
    TheDial drawSeconds: Smalltalk milliseconds // 1000.
    ThePainter isBusy ifFalse: [Round display show].! !
