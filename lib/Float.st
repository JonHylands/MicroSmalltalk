Float comment: 'A number with a fraction, to about 6 digits. It needs no memory of its own.'!

!Float class methodsFor: 'constants'!
pi
    ^3.141593! !

!Float methodsFor: 'converting'!
asFloat
    ^self!

fractionPart
    ^self - self truncated! !

!Float methodsFor: 'testing'!
isFloat
    ^true! !
