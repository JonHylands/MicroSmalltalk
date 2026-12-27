"Main start runs after every boot, like MicroPython's main.py."!

Object subclass: #Main
    instanceVariableNames: ''!

Smalltalk at: #Legs put: nil!

!Main class methodsFor: 'class initialization'!
initialize
    Legs := #('left' 'right') collect: [:each | Leg named: each]! !

!Main class methodsFor: 'startup'!
start
    Legs do: [:each | each lift; lower]! !
