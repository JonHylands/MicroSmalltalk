Object subclass: #Main
    instanceVariableNames: ''!

Smalltalk at: #Near put: nil!
Smalltalk at: #Far put: nil!
Smalltalk at: #Device put: nil!
Smalltalk at: #Got put: nil!

!Main class methodsFor: 'startup'!
start
    "Far is where the master is."
    Near := Line new.
    Far := Line new.
    Near other: Far.
    Far other: Near.
    Device := BioloidDevice on: Near id: 140 size: 80.
    Device shortAt: 0 put: 17165; at: 2 put: 2; at: 3 put: 140.
    Device allowWriting: 46 to: 47; allowWriting: 70 to: 73.
    Device onWrite: [:address :count | Got := {address. count}].
    Device read: 100 with: [:count | count > 241 ifFalse: [(ByteArray new: count) at: 1 put: count - 1; yourself]].
    Device write: 101 with: [:bytes | Got := bytes. bytes size < 200].
    Device start! !
