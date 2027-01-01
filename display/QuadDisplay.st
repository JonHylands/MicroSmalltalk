"A display with colors that is connected with four data lines (QSPI). It is a Canvas; show sends it to the display:

    display := SH8601
        on: (SPI sck: 11 data: #(4 5 6 7) selectPin: 12 frequency: 40000000 mode: 0)
        width: 368 height: 448.
    display start; fill: 16r0000FF; show.

Reset it before start, by its reset line. Each kind of chip has a subclass, which says in setup what its panel needs. Their commands are
the same: one byte that says over how many lines the rest comes, and the number of the command in the third.

Instance variables:
    spi     An SPI with four data lines.
    turn    A Semaphore that lets one process at a time show something."!

Canvas subclass: #QuadDisplay
    instanceVariableNames: 'spi turn'!

!QuadDisplay class methodsFor: 'instance creation'!
on: anSPI width: columns height: lines

    ^(self width: columns height: lines) spi: anSPI; yourself.! !

!QuadDisplay class methodsFor: 'constants'!
setup
    "Answer what the chip has to be told about its panel, as setUp wants it."

    self subclassResponsibility.!

columnGroup
    "Answer how many columns have to be sent together."

    ^1.!

lineGroup

    ^1.! !

!QuadDisplay methodsFor: 'initialization'!
spi: anSPI

    spi := anSPI.
    turn := Semaphore forMutualExclusion.! !

!QuadDisplay methodsFor: 'running'!
start
    "Set up the chip, show what is drawn so far, and switch the display on."

    self
        command: 16r36 with: #[0]; "the right way up; red comes first"
        command: 16r3A with: #[16r55]; "16 bits for each pixel"
        setUp;
        command: 16r11 with: #[]. "wake up, which takes a moment"
    Smalltalk wait: 120.
    self
        show;
        isOn: true.!

setUp
    "Tell the chip what it has to know about its panel: a command, how many bytes follow, and those bytes, again and again."

    | setup index count |
    setup := self class setup.
    index := 1.
    [index < setup size] whileTrue: [
        count := setup at: index + 1.
        self command: (setup at: index) with: (setup copyFrom: index + 2 to: index + 1 + count).
        index := index + 2 + count].!

isOn: aBoolean
    "Switch the picture on or off. The display keeps it."

    self command: (aBoolean ifTrue: [16r29] ifFalse: [16r28]) with: #[].! !

!QuadDisplay methodsFor: 'showing'!
show
    "Send all that is drawn to the display."

    self showY: 0 height: self height.!

showY: top height: lines
    "Send only some of the lines, which is faster."

    self showX: 0 y: top width: self width height: lines.!

showX: left y: top width: columns height: lines
    "Send only a part. The chip wants columns and lines in groups, so it can be a little more."

    | group first last from to |
    group := self class columnGroup.
    first := (left max: 0) // group * group.
    last := ((left + columns + group - 1) // group * group min: self width) - 1.
    group := self class lineGroup.
    from := (top max: 0) // group * group.
    to := ((top + lines + group - 1) // group * group min: self height) - 1.
    (first > last or: [from > to]) ifTrue: [^self].
    turn critical: [
        self
            command: 16r2A with: (self bytesFrom: first to: last);
            command: 16r2B with: (self bytesFrom: from to: to);
            sendColumns: first to: last lines: from to: to].!

sendColumns: first to: last lines: from to: to
    "Send the pixels. The first byte says that they come on four lines, and 16r2C is the command."

    | row pixels |
    row := self width * 2.
    pixels := self pixels.
    spi during: [
        spi write: #[16r32 0 16r2C 0].
        (first = 0 and: [last = (self width - 1)])
            ifTrue: [spi writeQuad: pixels from: from * row + 1 to: to + 1 * row]
            ifFalse: [from to: to do: [:y | spi writeQuad: pixels from: y * row + (first * 2) + 1 to: y * row + (last * 2) + 2]]].!

command: number with: bytes
    "Send a command. It goes over one line, as the first byte says."

    | start |
    start := ByteArray new: 4.
    start at: 1 put: 2; at: 3 put: number.
    spi write: start , bytes.!

bytesFrom: first to: last
    "Answer two numbers as the chip wants them, in two bytes each."

    ^(ByteArray new: 4)
        unsignedShortAt: 1 put: first bigEndian: true;
        unsignedShortAt: 3 put: last bigEndian: true;
        yourself.! !
