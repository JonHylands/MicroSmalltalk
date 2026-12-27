"Something that may be wrong. If nobody handles it, it is shown and signal answers nil."!

Exception subclass: #Warning
    instanceVariableNames: ''!

!Warning methodsFor: 'signaling'!
defaultAction
    Transcript show: self report; cr.
    ^nil! !
