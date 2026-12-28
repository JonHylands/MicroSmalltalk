"Main start runs after every boot, like MicroPython's main.py."!

Object subclass: #Main
    instanceVariableNames: ''!

Smalltalk at: #Lamps put: nil!

!Main class methodsFor: 'class initialization'!
initialize
    Lamps := #('kitchen' 'hall') collect: [:each | Lamp named: each]! !

!Main class methodsFor: 'startup'!
start
    Lamps do: [:each | each on; off]! !
