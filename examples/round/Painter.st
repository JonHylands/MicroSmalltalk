"Paints where a finger goes.

Instance variables:
    display    What to paint on.
    x          Where the finger was last.
    y          The same.
    until      The time in milliseconds when others may draw again, or nil while a finger is down."!

Object subclass: #Painter
    instanceVariableNames: 'display x y until'!

!Painter class methodsFor: 'instance creation'!
on: aDisplay

    ^self new initialize: aDisplay; yourself.! !

!Painter methodsFor: 'initialization'!
initialize: aDisplay

    display := aDisplay.
    until := 0.! !

!Painter methodsFor: 'testing'!
isBusy

    ^until isNil or: [until > Smalltalk milliseconds].! !

!Painter methodsFor: 'painting'!
follow: aTouchPanel

    aTouchPanel
        whenDown: [:newX :newY | self beginX: newX y: newY];
        whenMoved: [:newX :newY | self moveToX: newX y: newY];
        whenUp: [:lastX :lastY | until := Smalltalk milliseconds + 3000].!

beginX: newX y: newY
    "Begin with an empty display, unless there is a painting already."

    | isNew |
    isNew := self isBusy not.
    until := nil.
    isNew ifTrue: [
        display fill: 0; show].
    x := newX.
    y := newY.
    self moveToX: newX y: newY.!

moveToX: newX y: newY
    "Paint a line from the last place, and show only that part, with where the finger is."

    | middle |
    middle := display width // 2.
    display
        lineFromX: x y: y toX: newX y: newY width: 12 color: 16r40E0A0;
        showX: (x min: newX) - 8 y: (y min: newY) - 8 width: (x - newX) abs + 17 height: (y - newY) abs + 17;
        fillX: middle - 80 y: 40 width: 160 height: 28 color: 0;
        text: newX printString , ', ' , newY printString centerX: middle y: 42 font: Fonts medium color: 16rFFFFFF;
        showX: middle - 80 y: 40 width: 160 height: 28.
    x := newX.
    y := newY.! !
