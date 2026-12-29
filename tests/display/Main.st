Object subclass: #Main
    instanceVariableNames: ''!

Smalltalk at: #Bus put: nil!

!Main class methodsFor: 'startup'!
start
    Bus := FakeI2C new! !
