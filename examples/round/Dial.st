"A first picture for a display: a dial with ticks, a hand, and the time since the start.

Instance variables:
    canvas    What to draw on. If it is higher than wide, the dial is in the middle."!

Object subclass: #Dial
    instanceVariableNames: 'canvas'!

!Dial class methodsFor: 'instance creation'!
on: aCanvas

    ^self new initialize: aCanvas; yourself.! !

!Dial methodsFor: 'initialization'!
initialize: aCanvas

    canvas := aCanvas.! !

!Dial methodsFor: 'drawing'!
drawSeconds: seconds
    "Draw everything. seconds may be a Float."

    canvas fill: 16r000018.
    self
        drawTicks;
        drawArc: seconds;
        drawHand: seconds;
        drawTime: seconds.!

drawTicks
    "Draw one for each second, with every fifth longer."

    | middle isLong |
    middle := self middle.
    0 to: 59 do: [:i |
        isLong := i \\ 5 = 0.
        self
            drawRay: i * 6
            from: middle - (isLong ifTrue: [44] ifFalse: [34])
            to: middle - 24
            width: (isLong ifTrue: [5] ifFalse: [2])
            color: (isLong ifTrue: [16rFFFFFF] ifFalse: [16r8090B0])].!

drawArc: seconds
    "Draw how much of the minute is over, along the edge."

    canvas
        circleX: self middle y: self middleY radius: self middle width: 14 color: 16r203050;
        arcX: self middle y: self middleY radius: self middle width: 14 from: 0 sweep: seconds \\ 60 * 6 color: 16rFF9000.!

drawHand: seconds

    self drawRay: seconds \\ 60 * 6 from: -30 to: self middle - 52 width: 6 color: 16rFF3030.
    canvas diskX: self middle y: self middleY radius: 12 color: 16rFF3030.!

drawTime: seconds

    | whole |
    whole := seconds truncated.
    canvas
        text: 'MicroSmalltalk' centerX: self middle y: self middleY - 90 font: Fonts medium color: 16rFFFFFF;
        text: (self twoDigits: whole // 60) , ':' , (self twoDigits: whole \\ 60)
            centerX: self middle
            y: self middleY + 40
            font: Fonts digits
            color: 16r40E0A0.!

drawRay: degrees from: near to: far width: thickness color: color
    "Draw a line away from the middle."

    | angle across down |
    angle := degrees * 0.0174532925.
    across := angle sin.
    down := angle cos negated.
    canvas
        lineFromX: across * near + self middle
        y: down * near + self middleY
        toX: across * far + self middle
        y: down * far + self middleY
        width: thickness
        color: color.! !

!Dial methodsFor: 'private'!
middle

    ^canvas width - 1 / 2.0.!

middleY

    ^canvas height - 1 / 2.0.!

twoDigits: anInteger

    ^(anInteger < 10 ifTrue: ['0'] ifFalse: ['']) , anInteger printString.! !
