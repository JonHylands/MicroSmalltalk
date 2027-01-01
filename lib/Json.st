"Reads and writes JSON, for configuration files for example:

    config := Json read: (File named: 'config.json') contents.
    config at: 'speed' put: 40.
    (File named: 'config.json') contents: (Json write: config)

An object is a Dictionary with Strings as keys, a list is an Array, and null is nil. A Dictionary
keeps the order of its keys, so what is written has the same order as what was read."!

Object subclass: #Json
    instanceVariableNames: ''!

!Json class methodsFor: 'converting'!
read: aString
    "Answer what is written in aString. If it is not proper JSON, that is an Error that says in which
    line and column. So is a number that has no room in a SmallInteger or a Float, and a key that is
    twice in the same object."

    ^JsonReader new read: aString.!

write: anObject
    "Answer a String with anObject as JSON. It can be a Dictionary, an Array, a String, a number, a
    Boolean or nil, and so can everything in it. A Symbol is written as a String."

    ^JsonWriter new write: anObject.!

writeLine: anObject
    "The same, but all in one line and without spaces: for messages, where people do not look."

    ^JsonWriter new writeLine: anObject.!

depthLimit
    "Answer how many objects and lists can be inside each other. Each takes some of the stack."

    ^20.! !
