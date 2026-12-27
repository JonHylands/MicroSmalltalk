extend: Behavior

superclass
    ^superclass

inheritsFrom: aClass
    | c |
    c := superclass.
    [c == nil] whileFalse: [c == aClass ifTrue: [^true]. c := c superclass].
    ^false
