"A sensor that measures a distance with light, on an I2C bus. All of these start out with
the same address, 16r29. To use several, connect a pin to the shutdown input of each, make
them all, and only then send start to one after the other: each moves to its own address.

Send update often, from one process. It never waits, and distance is what came last."!

Object subclass: #RangeSensor
    instanceVariableNames: 'i2c address current shutdown isStarted reading status readAt errors'!

!RangeSensor class methodsFor: 'instance creation'!
on: anI2C
    ^self new setI2C: anI2C address: 16r29 shutdown: nil!

on: anI2C address: anInteger shutdown: pinNumber
    "Switched off until start"
    ^self new setI2C: anI2C address: anInteger shutdown: (Pin output: pinNumber)! !

!RangeSensor methodsFor: 'initialization'!
setI2C: anI2C address: anInteger shutdown: aPin
    i2c := anI2C.
    address := current := anInteger.
    shutdown := aPin.
    errors := 0.
    self switchOff!

switchOff
    shutdown isNil ifFalse: [shutdown low].
    isStarted := false.
    readAt := reading := nil! !

!RangeSensor methodsFor: 'running'!
start
    "This waits, up to a second. A DeviceError if the sensor does not answer; then it is
    switched off, not to be in the way of the next one. To start it once more does no harm."
    [self startNow] ifCurtailed: [self switchOff]!

startNow
    self switchOff.
    shutdown isNil ifFalse: [Smalltalk wait: 10. shutdown high. Smalltalk wait: 50].
    current := (i2c hasDeviceAt: address) ifTrue: [address] ifFalse: [16r29].
    self isRightModel ifFalse: [^DeviceError signal: 'this is not a ' , self class name].
    self setUp.
    current = address ifFalse: [
        self at: self addressRegister put: address.
        current := address].
    self startMeasuring.
    isStarted := true!

update
    "See if there is a new measurement. A sensor that does not answer is counted in errors."
    isStarted ifTrue: [[self isReady ifTrue: [
        self takeReading.
        readAt := Smalltalk milliseconds]]
        on: DeviceError
        do: [:e | errors := errors + 1]]! !

!RangeSensor methodsFor: 'reading'!
distance
    "In mm; nil if the sensor sees nothing, or does not work (see isWorking)"
    ^(self isWorking and: [self isValid]) ifTrue: [reading]!

isWorking
    "Has it measured lately, whether it saw something or not?"
    ^readAt notNil and: [self age < 250]!

age
    "Milliseconds since the last measurement, or nil"
    ^readAt ifNotNil: [Smalltalk millisecondsSince: readAt]!

status
    "What the sensor says about its last measurement, as in its data sheet"
    ^status!

errors
    ^errors! !

!RangeSensor methodsFor: 'registers'!
read: count from: register
    i2c write: (self bytesFor: register) to: current.
    ^i2c read: count from: current!

at: register
    ^(self read: 1 from: register) at: 1!

at: register put: aByte
    self at: register putAll: (ByteArray with: aByte)!

at: register putAll: bytes
    i2c write: (self bytesFor: register) , bytes to: current!

at: register putWord: anInteger
    self at: register putAll: (self bytesFor: anInteger)!

bytesFor: anInteger
    ^(ByteArray new: 2) unsignedShortAt: 1 put: anInteger bigEndian: true; yourself! !
