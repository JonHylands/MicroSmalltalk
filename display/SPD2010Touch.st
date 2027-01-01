"The touch panel of a display with the chip SPD2010, on an I2C bus.

    touch := SPD2010Touch on: (I2C scl: #scl sda: #sda).
    touch
        whenDown: [:x :y | ...];
        whenMoved: [:x :y | ...];
        whenUp: [:x :y | ...];
        start.

Reset it before start, by its reset line. The blocks run one at a time, in a process of their own, and say where the first finger
is, or was. fingers answers all of them.

Instance variables:
    i2c        The bus.
    fingers    An Array for each finger that is down: x, y and how hard it presses.
    last       The first of these, or nil if there is none.
    down       A block for x and y, or nil.
    moved      The same.
    up         The same.
    silent     How many times in a row the chip had nothing new to tell.
    timer      A Timer that asks the chip again and again."!

Object subclass: #SPD2010Touch
    instanceVariableNames: 'i2c fingers last down moved up silent timer'!

!SPD2010Touch class methodsFor: 'instance creation'!
on: anI2C

    ^self new initialize: anI2C; yourself.! !

!SPD2010Touch methodsFor: 'initialization'!
initialize: anI2C

    i2c := anI2C.
    fingers := #().
    silent := 0.! !

!SPD2010Touch methodsFor: 'reacting'!
whenDown: aBlock
    "Evaluate aBlock with x and y when a finger touches the display."

    down := aBlock.!

whenMoved: aBlock
    "Evaluate aBlock with x and y when it has moved."

    moved := aBlock.!

whenUp: aBlock
    "Evaluate aBlock with the last x and y when it has left."

    up := aBlock.! !

!SPD2010Touch methodsFor: 'accessing'!
fingers
    "Answer an Array for each finger that is down, with x, y and how hard it presses, from 1 to 255."

    ^fingers.!

chipName
    "Answer what the chip says that it is: SPD2010 in two parts, of 4 bytes each."

    ^(self read: 18 from: #[16r26 0]) copyFrom: 11 to: 18.! !

!SPD2010Touch methodsFor: 'running'!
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
    self
        forgetLostFingers;
        tell.!

forgetLostFingers
    "While a finger is down there is something new 50 times a second, also if it does not move. If not, it has left, and the chip
    told that while nobody looked, since it does not keep what was not read."

    silent > 5 ifTrue: [fingers := #()].!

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

!SPD2010Touch methodsFor: 'chip'!
update
    "Ask the chip for its state, and do what that calls for: start it in steps after a reset, or read the fingers."

    | status what state length |
    silent := silent + 1.
    status := self read: 4 from: #[16r20 0].
    what := status at: 1.
    state := status at: 2.
    length := status unsignedShortAt: 3 bigEndian: false.
    (state bitAnd: 16r40) > 0 ifTrue: [
        ^self
            clearInterrupt;
            send: #[4 0 1 0]]. "start its processor"
    (state bitAnd: 16r20) > 0 ifTrue: [
        ^self
            send: #[16r50 0 0 0]; "report fingers"
            send: #[16r46 0 0 0]; "begin"
            clearInterrupt].
    (what bitAnd: 3) > 0 & (length > 4) ifTrue: [^self readReport: length hasFingers: (what bitAnd: 1) > 0].
    (state bitAnd: 8) > 0 & (length = 0 or: [(what bitAnd: 8) > 0]) ifTrue: [self clearInterrupt].!

readReport: length hasFingers: aBoolean
    "Read the fingers, and then all that is left, or the chip has nothing new to tell."

    | report status tries more |
    report := self read: length from: #[0 3].
    silent := 0.
    fingers := aBoolean ifTrue: [self fingersIn: report] ifFalse: [#()].
    tries := 0.
    [status := self read: 8 from: #[16rFC 2].
    (status at: 6) = 0 and: [tries < 5]] whileTrue: [
        more := status unsignedShortAt: 3 bigEndian: false.
        more > 0 ifTrue: [self read: more from: #[0 3]].
        tries := tries + 1].
    (status at: 6) = 16r82 ifTrue: [self clearInterrupt].!

fingersIn: report
    "Answer the fingers that press. There are 6 bytes for each, after the first 4: a number, x, y, the high bits of both, how
    hard it presses, which is 0 when it has left, and one more."

    | found high |
    found := #().
    5 to: report size - 5 by: 6 do: [:i |
        high := report at: i + 3.
        ((report at: i) <= 10 and: [(report at: i + 4) > 0]) ifTrue: [
            found := found , {{high // 16 * 256 + (report at: i + 1). high \\ 16 * 256 + (report at: i + 2). report at: i + 4}}]].
    ^found.!

clearInterrupt

    self send: #[2 0 1 0].!

send: bytes

    i2c write: bytes to: 16r53.!

read: count from: register
    "register has two bytes."

    i2c write: register to: 16r53.
    ^i2c read: count from: 16r53.! !
