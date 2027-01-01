"Something that a Speaker can play.

    beep := Sound tone: 880 for: 150.
    alarm := beep , (Sound silence: 80) , beep.

Samples are 16-bit numbers, 16000 for each second, so a second takes 32 KB.

Instance variables:
    samples    A ByteArray with two bytes for each, the low one first."!

Object subclass: #Sound
    instanceVariableNames: 'samples'!

!Sound class methodsFor: 'instance creation'!
tone: hertz for: milliseconds

    ^self tone: hertz for: milliseconds volume: 50.!

tone: hertz for: milliseconds volume: percent
    "Answer a pure tone. The notes of a piano go from 28 to 4186 Hz, but a small speaker needs 400 or more."

    ^self samples: (Smalltalk
        tone: (self bytesFor: milliseconds)
        hertz: hertz
        rate: self rate
        volume: percent).!

silence: milliseconds

    ^self samples: (self bytesFor: milliseconds).!

samples: bytes
    "Answer a sound with these samples, from a recording for example."

    ^self new initialize: bytes; yourself.! !

!Sound class methodsFor: 'constants'!
rate
    "Answer how many samples there are in a second."

    ^16000.! !

!Sound class methodsFor: 'private'!
bytesFor: milliseconds

    ^ByteArray new: self rate // 1000 * milliseconds * 2.! !

!Sound methodsFor: 'initialization'!
initialize: bytes

    samples := bytes.! !

!Sound methodsFor: 'accessing'!
samples

    ^samples.!

duration
    "Answer how long it is, in milliseconds."

    ^samples size // 2 * 1000 // self class rate.! !

!Sound methodsFor: 'combining'!
, aSound
    "Answer this, and then the other one."

    ^self class samples: samples , aSound samples.! !
