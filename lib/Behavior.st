!Behavior methodsFor: 'accessing'!
superclass
    ^superclass! !

!Behavior methodsFor: 'testing'!
inheritsFrom: aClass
    | c |
    c := superclass.
    [c == nil] whileFalse: [c == aClass ifTrue: [^true]. c := c superclass].
    ^false! !
