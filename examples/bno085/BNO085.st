"A BNO085 motion sensor in its UART-RVC mode, in which it works out roll, pitch and yaw by
itself and sends them 100 times a second. On Adafruit's board connect P0 to 3V for that
mode, SDA to the rx pin, and power; nothing else."!

Object subclass: #BNO085
    instanceVariableNames: 'uart reader record arrived timeout records errors'!

!BNO085 class methodsFor: 'instance creation'!
tx: outPin rx: inPin
    "Nothing is sent, but the port needs both pins."
    ^self on: (UART tx: outPin rx: inPin baud: 115200)!

on: aUART
    ^self new setUART: aUART; start; yourself! !

!BNO085 methodsFor: 'initialization'!
setUART: aUART
    uart := aUART.
    timeout := 100.
    records := errors := 0!

timeout: milliseconds
    "After so long without a record there is no signal."
    timeout := milliseconds! !

!BNO085 methodsFor: 'running'!
start
    self stop.
    reader := [[self readRecord] repeat] newProcess.
    reader name: 'BNO085'; priority: Processor userInterruptPriority; resume!

stop
    reader isNil ifFalse: [reader terminate].
    reader := record := nil! !

!BNO085 methodsFor: 'reading'!
attitude
    "Roll, pitch and yaw in degrees, all at the same time; nil if there is no signal.
    Seen along the sensor's y axis: roll is positive if the right side, x, is down, and
    pitch if the front is up.
    Yaw is 0 where it was switched on, not north. It grows clockwise, seen from above, if
    the side with the chip is up, and goes from -180 to 180."
    | r |
    ^(r := self record) ifNotNil: [
        {(r shortAt: 6 bigEndian: false) / 100.0.
         (r shortAt: 4 bigEndian: false) / 100.0.
         (r shortAt: 2 bigEndian: false) / 100.0}]!

roll
    ^self attitude ifNotNil: [:a | a at: 1]!

pitch
    ^self attitude ifNotNil: [:a | a at: 2]!

yaw
    ^self attitude ifNotNil: [:a | a at: 3]!

centidegrees
    "Yaw, pitch and roll as the sensor sends them, or nil"
    | r |
    ^(r := self record) ifNotNil: [
        {r shortAt: 2 bigEndian: false. r shortAt: 4 bigEndian: false. r shortAt: 6 bigEndian: false}]!

age
    "Milliseconds since the last record, or nil"
    ^arrived ifNotNil: [Smalltalk millisecondsSince: arrived]!

acceleration
    "x y z in g; nil if there is no signal"
    | r |
    ^(r := self record) ifNotNil: [
        {(r shortAt: 8 bigEndian: false) / 1000.0.
         (r shortAt: 10 bigEndian: false) / 1000.0.
         (r shortAt: 12 bigEndian: false) / 1000.0}]! !

!BNO085 methodsFor: 'testing'!
hasSignal
    ^self record notNil!

records
    "How many have arrived"
    ^records!

errors
    "How many of them were damaged"
    ^errors! !

!BNO085 methodsFor: 'showing'!
show
    "Five times a second, until Ctrl-C."
    [| a |
     a := self attitude.
     a isNil ifTrue: [Transcript show: 'no signal'] ifFalse: [
        #('roll ' ' pitch ' ' yaw ') doWithIndex: [:name :i |
            Transcript show: name; show: ((a at: i) printShowingDecimalPlaces: 1)]].
     Transcript cr.
     Smalltalk wait: 200 ms] repeat! !

!BNO085 methodsFor: 'private'!
record
    "The last one, unless it is too old"
    | r |
    r := record.
    ^(r isNil or: [(Smalltalk millisecondsSince: arrived) > timeout]) ifFalse: [r]!

readRecord
    "Two bytes 16rAA, then a counter, yaw, pitch, roll and x, y, z, three bytes for nothing,
    and the sum of all that. record is replaced, not changed, so whoever has it can go on."
    | bytes |
    [uart next = 16rAA and: [uart next = 16rAA]] whileFalse.
    Smalltalk wait: 2 ms. "it takes 1.5; so there is no need to wake up for each byte"
    bytes := uart next: 17.
    records := records + 1.
    ((bytes sumFrom: 1 to: 16) bitAnd: 255) = (bytes at: 17)
        ifTrue: [
            arrived := Smalltalk milliseconds.
            record := bytes]
        ifFalse: [
            "Perhaps this began in the middle of one. There is a pause before the next."
            errors := errors + 1.
            Smalltalk wait: 3 ms.
            uart read]! !
