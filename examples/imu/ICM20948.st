"An ICM20948 motion sensor: acceleration, rotation and magnetic field. They all use the
same axes, which are right-handed: with x to the right and z towards you, y points up.
On Adafruit's board the arrow for y is printed the other way round."!

Object subclass: #ICM20948
    instanceVariableNames: 'i2c address offset fieldOffset'!

!ICM20948 class methodsFor: 'instance creation'!
on: anI2C
    ^self on: anI2C address: 16r69!

on: anI2C address: aNumber
    "The address is 16r68 if the pin AD0 is low."
    ^self new setI2C: anI2C address: aNumber; start; yourself! !

!ICM20948 methodsFor: 'initialization'!
setI2C: anI2C address: aNumber
    i2c := anI2C.
    address := aNumber.
    offset := #(0 0 0).
    fieldOffset := #(0 0 0)!

start
    "Up to 4 g, 500 degrees a second, and about 50 Hz of bandwidth."
    self bank: 0.
    (self register: 0) = 16rEA ifFalse: [^DeviceError signal: 'this is not an ICM20948'].
    self register: 16r06 put: 16r80. "reset"
    Smalltalk wait: 100.
    self register: 16r06 put: 16r01. "awake, best clock"
    Smalltalk wait: 40.
    self bank: 2.
    self register: 16r01 put: 16r1B. "gyroscope"
    self register: 16r14 put: 16r1B. "accelerometer"
    self bank: 0.
    self register: 16r0F put: 16r02. "the magnetometer is a device of its own, on the same bus"
    (i2c byteFrom: 16r0C register: 16r01) = 16r09 ifFalse: [^DeviceError signal: 'the magnetometer does not answer'].
    i2c byte: 16r01 to: 16r0C register: 16r32. "reset"
    Smalltalk wait: 10.
    i2c byte: 16r08 to: 16r0C register: 16r31. "100 readings a second"
    Smalltalk wait: 50! !

!ICM20948 methodsFor: 'reading'!
acceleration
    "x y z in g. At rest, the axis that points up reads 1."
    ^(self three: 16r2D) collect: [:each | each / 8192.0]!

rotation
    "x y z in degrees per second."
    | raw |
    raw := self three: 16r33.
    ^{self rate: raw at: 1. self rate: raw at: 2. self rate: raw at: 3}!

magneticField
    "x y z in microtesla. The earth's is 25 to 65, once calibrateField has found out
    what the board itself adds."
    | raw |
    raw := self rawField.
    ^{(raw at: 1) - (fieldOffset at: 1). (raw at: 2) - (fieldOffset at: 2). (raw at: 3) - (fieldOffset at: 3)}!

temperature
    "Of the chip, in degrees Celsius."
    ^((i2c read: 2 from: address register: 16r39) shortAt: 1 bigEndian: true) / 333.87 + 21! !

!ICM20948 methodsFor: 'attitude'!
attitude
    "Roll, pitch and heading in degrees, for a board held still: it takes what the
    accelerometer shows for up. Seen along x, with z up: roll is positive if the right
    side is down, pitch if the front is up, and heading is clockwise from magnetic north."
    | up field ax ay az mx my mz eastX eastY eastZ size |
    up := self acceleration.
    field := self magneticField.
    ax := up at: 1. ay := up at: 2. az := up at: 3.
    mx := field at: 1. my := field at: 2. mz := field at: 3.
    size := (ax squared + ay squared + az squared) sqrt.
    eastX := my * az - (mz * ay).
    eastY := mz * ax - (mx * az).
    eastZ := mx * ay - (my * ax).
    ^{(ay arcTan: az) radiansToDegrees.
      (ax arcTan: (ay squared + az squared) sqrt) radiansToDegrees.
      (eastX arcTan: ay * eastZ - (az * eastY) / size) radiansToDegrees \\ 360}! !

!ICM20948 methodsFor: 'calibration'!
calibrate
    "Keep it still for a second. What the gyroscope shows now is zero."
    | x y z raw |
    x := y := z := 0.
    200 timesRepeat: [
        raw := self three: 16r33.
        x := x + (raw at: 1).
        y := y + (raw at: 2).
        z := z + (raw at: 3).
        Smalltalk wait: 5].
    offset := {x. y. z}!

calibrateField
    "Turn it slowly through all directions for 30 seconds, away from metal. The readings
    lie on a ball then, and its center is what the board adds. Answers the center, which
    can be set with fieldOffset: the next time."
    | x y z radius raw dx dy dz distance step |
    x := y := z := 0.0.
    radius := 50.0.
    1500 timesRepeat: [
        raw := self rawField.
        dx := (raw at: 1) - x. dy := (raw at: 2) - y. dz := (raw at: 3) - z.
        distance := (dx squared + dy squared + dz squared) sqrt max: 1.
        step := (distance - radius max: -10) min: 10.
        radius := step * 0.01 + radius.
        step := step * 0.03 / distance.
        x := dx * step + x. y := dy * step + y. z := dz * step + z.
        Smalltalk wait: 20].
    ^fieldOffset := {x. y. z}!

fieldOffset: anArray
    fieldOffset := anArray! !

!ICM20948 methodsFor: 'showing'!
show
    "Five times a second, until Ctrl-C."
    [self show: 'acceleration' values: self acceleration places: 2.
     self show: 'rotation' values: self rotation places: 0.
     self show: 'field' values: self magneticField places: 1.
     self show: 'roll pitch heading' values: self attitude places: 0.
     Transcript cr.
     Smalltalk wait: 200] repeat!

show: aString values: anArray places: places
    Transcript show: aString.
    anArray do: [:each | Transcript show: ' '; show: (each printShowingDecimalPlaces: places)].
    Transcript show: '  '! !

!ICM20948 methodsFor: 'private'!
bank: aNumber
    self register: 16r7F put: aNumber * 16!

register: aNumber
    ^i2c byteFrom: address register: aNumber!

register: aNumber put: aByte
    i2c byte: aByte to: address register: aNumber!

three: register
    | bytes |
    bytes := i2c read: 6 from: address register: register.
    ^{bytes shortAt: 1 bigEndian: true. bytes shortAt: 3 bigEndian: true. bytes shortAt: 5 bigEndian: true}!

rawField
    | bytes |
    bytes := i2c read: 8 from: 16r0C register: 16r11. "the last byte lets it go on"
    ((bytes at: 8) bitAnd: 8) = 0 ifFalse: [^DeviceError signal: 'the magnetic field is too strong'].
    ^{(bytes shortAt: 1 bigEndian: false) * 0.15.
      (bytes shortAt: 3 bigEndian: false) * -0.15.
      (bytes shortAt: 5 bigEndian: false) * -0.15}!

rate: raw at: i
    "offset is the sum of 200 readings, and 65.5 are a degree per second."
    ^((raw at: i) - ((offset at: i) / 200)) / 65.5! !
