Object subclass: #Main
    instanceVariableNames: ''!

Smalltalk at: #Bus put: nil!
Smalltalk at: #Seen put: nil!

!Main class methodsFor: 'startup'!
start

    Bus := FakeTouch new.! !

!Main class methodsFor: 'showing'!
show: aCanvas
    "Print the pixels: . is black, # is white, r, g and b are those colors, and + is anything else."

    | pixels index |
    pixels := aCanvas pixels.
    index := 1.
    aCanvas height timesRepeat: [
        aCanvas width timesRepeat: [
            Transcript show: (self nameOf: (pixels unsignedShortAt: index bigEndian: true)).
            index := index + 2].
        Transcript cr].!

nameOf: color

    color = 0 ifTrue: [^'.'].
    color = 16rFFFF ifTrue: [^'#'].
    color = 16rF800 ifTrue: [^'r'].
    color = 16r07E0 ifTrue: [^'g'].
    color = 16r001F ifTrue: [^'b'].
    ^'+'.! !
