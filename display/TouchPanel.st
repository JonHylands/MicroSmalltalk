"The touch panel of a display, on an I2C bus. Each kind of chip has a subclass.

    touch := FT3168 on: (I2C scl: #scl sda: #sda).
    touch
        whenDown: [:x :y | ...];
        whenMoved: [:x :y | ...];
        whenUp: [:x :y | ...];
        start.

Reset it before start, by its reset line. The blocks run one at a time, in a process of their own, and say where the first finger
is, or was. fingers answers all of them.

Instance variables:
    i2c        The bus.
    fingers    An Array for each finger that is down: x, y, and with some chips how hard it presses.
    last       The first of these, or nil if there is none.
    down       A block for x and y, or nil.
    moved      The same.
    up         The same.
    timer      A Timer that asks the chip again and again."!

Object subclass: #TouchPanel
    instanceVariableNames: 'i2c fingers last down moved up timer'!

!TouchPanel class methodsFor: 'instance creation'!
on: anI2C

    ^self new initialize: anI2C; yourself.! !

!TouchPanel methodsFor: 'initialization'!
initialize: anI2C

    i2c := anI2C.
    fingers := #().! !

!TouchPanel methodsFor: 'reacting'!
whenDown: aBlock
    "Evaluate aBlock with x and y when a finger touches the display."

    down := aBlock.!

whenMoved: aBlock
    "Evaluate aBlock with x and y when it has moved."

    moved := aBlock.!

whenUp: aBlock
    "Evaluate aBlock with the last x and y when it has left."

    up := aBlock.! !

!TouchPanel methodsFor: 'accessing'!
fingers
    "Answer an Array for each finger that is down, with x and y, and with some chips how hard it presses, from 1 to 255."

    ^fingers.! !

!TouchPanel methodsFor: 'running'!
start
    "Look for fingers 50 times a second. It is a DeviceError if the chip is not there."

    self update.
    timer := Timer every: 20 do: [self check].!

stop

    timer ifNotNil: [timer stop].
    timer := nil.!

check
    "Look, and evaluate the blocks. The chip does not always answer while it is busy; then the next time will do."

    [self update] on: DeviceError do: [:e | ^self].
    self tell.!

tell
    "Evaluate the block for what the first finger has done."

    | before |
    before := last.
    last := fingers isEmpty ifTrue: [nil] ifFalse: [fingers at: 1].
    before isNil ifTrue: [
        last ifNotNil: [self evaluate: down at: last].
        ^self].
    last isNil ifTrue: [^self evaluate: up at: before].
    ((last at: 1) = (before at: 1) and: [(last at: 2) = (before at: 2)]) ifFalse: [self evaluate: moved at: last].!

evaluate: aBlock at: finger

    aBlock ifNotNil: [aBlock value: (finger at: 1) value: (finger at: 2)].! !

!TouchPanel methodsFor: 'chip'!
update
    "Ask the chip, and set fingers."

    self subclassResponsibility.! !
