"A named text or bytes in the flash of the board, for a configuration for example:

    (File named: 'config.txt') contents: 'speed=40'.
    (File named: 'config.txt') contents

A File only knows its name, so it can be made before anything has that name. Contents are always
saved as a whole. If the power fails meanwhile, or the process is terminated, the old ones are still
there. Saving the same again does nothing.

Files share 128 KB with Settings, and what they contained before takes room until the board starts
again. So do not save all the time, and do not count on more than about 60 KB in all. When there is
no room, that is a DeviceError. Another program, board table or firmware does not change files.

Instance variables:
    name    A String of up to 63 characters. There are no directories, but it can have slashes."!

Object subclass: #File
    instanceVariableNames: 'name'!

!File class methodsFor: 'instance creation'!
named: aString

    ^self new initialize: aString; yourself.! !

!File class methodsFor: 'all files'!
names
    "Answer an Array with the names of all files."

    | names name |
    names := #().
    [(name := Smalltalk fileName: names size + 1) notNil] whileTrue: [names := names , {name}].
    ^names.!

show
    "Show the names and sizes of all files in the Transcript."

    self names do: [:name |
        Transcript show: name , '  ' , (Smalltalk fileSize: name) printString; cr].! !

!File methodsFor: 'initialization'!
initialize: aString

    name := aString asString.! !

!File methodsFor: 'accessing'!
name

    ^name.!

size
    "Answer the number of bytes. It is an error if there is no such file."

    ^(Smalltalk fileSize: name) ifNil: [self missing].!

contents
    "Answer everything in the file as a String. It is an error if there is no such file."

    ^self contentsIfAbsent: [self missing].!

contentsIfAbsent: aBlock
    "Answer everything in the file as a String, or the value of aBlock if there is no such file."

    ^(Smalltalk fileAt: name) ifNil: [aBlock value].!

contents: aString
    "Save aString, which can also be a ByteArray, instead of what was in the file. Other processes
    can run meanwhile, and find the old contents until the new ones are complete."

    | handle next |
    handle := Smalltalk beginFile: name with: aString.
    handle isNil ifTrue: [^self].

    next := 1.
    [next isNil] whileFalse: [next := Smalltalk continueFile: handle with: aString from: next].! !

!File methodsFor: 'testing'!
exists

    ^(Smalltalk fileSize: name) notNil.! !

!File methodsFor: 'removing'!
remove
    "Remove this file, if it is there."

    Smalltalk removeFile: name.! !

!File methodsFor: 'private'!
missing

    ^self error: 'there is no file ' , name.! !
