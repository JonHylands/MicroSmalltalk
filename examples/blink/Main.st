Object subclass: #Main
    instanceVariableNames: ''!

Smalltalk at: #Light put: nil!

!Main class methodsFor: 'startup'!
start
    Light := Blinker new.
    Light run! !
