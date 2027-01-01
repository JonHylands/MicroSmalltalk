"A picture in memory to draw on, with colors. A display is a Canvas that can also
show itself, such as SPD2010.

    canvas := Canvas width: 200 height: 100.
    canvas
        fill: 16r000020;
        diskX: 50 y: 50 radius: 30 color: 16rFF8000;
        text: 'Hello' x: 100 y: 40 font: Fonts small color: 16rFFFFFF.

A color is 16rRRGGBB: red, green and blue, each from 0 to 16rFF. To let what is below shine through, use an Array with the color and
how much it covers in percent, {16rFF8000. 50}. The left upper corner is x 0 and y 0. Edges are smooth, and
numbers can be Floats. What is outside is left out. A pixel takes 2 bytes, so this is for boards with PSRAM.

Instance variables:
    canvas    An Array with the pixels in a ByteArray, the width and the height, as the primitives want it."!

Object subclass: #Canvas
    instanceVariableNames: 'canvas'!

!Canvas class methodsFor: 'instance creation'!
width: columns height: lines
    "Answer a black canvas."

    ^self new initializeWidth: columns height: lines; yourself.! !

!Canvas methodsFor: 'initialization'!
initializeWidth: columns height: lines

    canvas := {ByteArray new: columns * lines * 2. columns. lines}.! !

!Canvas methodsFor: 'accessing'!
width

    ^canvas at: 2.!

height

    ^canvas at: 3.!

pixels
    "Answer the ByteArray with two bytes for each pixel, row by row: 5 bits of red, 6 of green and 5 of blue."

    ^canvas at: 1.!

canvas
    "Answer what the primitives want."

    ^canvas.! !

!Canvas methodsFor: 'areas'!
fill: color
    "Make everything this color."

    self fillX: 0 y: 0 width: self width height: self height color: color.!

fillX: x y: y width: columns height: lines color: color
    "Fill a rectangle."

    Smalltalk canvas: canvas rectangle: {x. y. columns. lines} color: color.!

diskX: x y: y radius: radius color: color
    "Fill a circle around x, y."

    Smalltalk canvas: canvas ring: {x. y. radius. 0. 0. 360. 0} color: color.!

triangleX: x1 y: y1 x: x2 y: y2 x: x3 y: y3 color: color
    "Fill a triangle."

    Smalltalk canvas: canvas triangle: {x1. y1. x2. y2. x3. y3} color: color.!

fillX: x y: y width: columns height: lines from: topColor to: bottomColor
    "Fill a rectangle with one color that becomes another from the top to the bottom."

    Smalltalk canvas: canvas gradient: {x. y. columns. lines} colors: {topColor. bottomColor}.! !

!Canvas methodsFor: 'lines'!
lineFromX: x1 y: y1 toX: x2 y: y2 width: thickness color: color
    "Draw a line with round ends."

    Smalltalk canvas: canvas line: {x1. y1. x2. y2. thickness} color: color.!

circleX: x y: y radius: radius width: thickness color: color
    "Draw a circle around x, y. The line is inside of the radius."

    Smalltalk canvas: canvas ring: {x. y. radius. radius - thickness. 0. 360. 0} color: color.!

arcX: x y: y radius: radius width: thickness from: degrees sweep: moreDegrees color: color
    "Draw a part of a circle. It begins at degrees, clockwise from the top, and goes on for moreDegrees, or back if that
    is negative. The line is inside of the radius."

    Smalltalk canvas: canvas ring: {x. y. radius. radius - thickness. degrees. moreDegrees. 0} color: color.!

roundArcX: x y: y radius: radius width: thickness from: degrees sweep: moreDegrees color: color
    "The same with round ends, which are added at both."

    Smalltalk canvas: canvas ring: {x. y. radius. radius - thickness. degrees. moreDegrees. 1} color: color.! !

!Canvas methodsFor: 'text'!
text: aString x: x y: y font: aFont color: color
    "Draw a line of text. x and y are its left upper corner. Fonts has the fonts."

    Smalltalk canvas: canvas at: {x. y} color: color text: aString font: aFont.!

text: aString centerX: x y: y font: aFont color: color
    "Draw a line of text with its middle at x and its top at y."

    self text: aString x: x - ((self widthOf: aString font: aFont) // 2) y: y font: aFont color: color.!

widthOf: aString font: aFont
    "Answer how many pixels wide a line of text is."

    ^Smalltalk widthOf: aString font: aFont.!

heightOf: aFont
    "Answer how many pixels a line of text is high."

    ^aFont at: 1.! !

!Canvas methodsFor: 'copying pictures'!
jpeg: bytes x: x y: y
    "Draw a JPEG picture, as it is in a file. It has to be a baseline one, not progressive."

    Smalltalk canvas: canvas at: {x. y} jpeg: bytes workspace: (ByteArray new: 4096).!

draw: aCanvas x: x y: y
    "Copy another canvas to x, y."

    self draw: aCanvas x: x y: y left: 0 top: 0 width: aCanvas width height: aCanvas height.!

draw: aCanvas x: x y: y left: left top: top width: columns height: lines
    "Copy a part of another canvas, or of this one, to x, y."

    Smalltalk canvas: canvas copy: {x. y. left. top. columns. lines} from: aCanvas canvas.! !
