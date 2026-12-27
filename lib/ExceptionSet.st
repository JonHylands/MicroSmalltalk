ExceptionSet comment: 'Several classes of exceptions, for one on:do:.'!

!ExceptionSet methodsFor: 'initialization'!
setExceptions: anArray
    exceptions := anArray! !

!ExceptionSet methodsFor: 'accessing'!
asExceptionArray
    ^exceptions!

, anExceptionClass
    ^ExceptionSet new setExceptions: exceptions , anExceptionClass asExceptionArray! !
