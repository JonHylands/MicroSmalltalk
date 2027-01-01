"A dial on an AMOLED display. Paint on it with a finger; the dial comes back 3 seconds after that."!

Object subclass: #Main
    instanceVariableNames: ''!

Smalltalk at: #Amoled put: nil!
Smalltalk at: #TheDial put: nil!
Smalltalk at: #ThePainter put: nil!

!Main class methodsFor: 'startup'!
start

    Amoled := AmoledBoard new.
    TheDial := Dial on: Amoled display.
    ThePainter := Painter on: Amoled display.
    TheDial drawSeconds: 0.
    Amoled start.
    ThePainter follow: Amoled touch.
    Timer every: 1 second do: [self showTime].!

showTime

    ThePainter isBusy ifTrue: [^self].
    TheDial drawSeconds: Smalltalk milliseconds // 1000.
    ThePainter isBusy ifFalse: [Amoled display show].! !
