class: Pin
superclass: Object
variables: number

"A digital input or output, by GPIO number."

class >> output: aNumber
    ^self new setNumber: aNumber mode: 3

class >> input: aNumber
    ^self new setNumber: aNumber mode: 0

class >> inputPullUp: aNumber
    "Reads high unless something pulls it low, such as a button to ground."
    ^self new setNumber: aNumber mode: 1

class >> inputPullDown: aNumber
    ^self new setNumber: aNumber mode: 2

setNumber: aNumber mode: mode
    number := aNumber.
    Smalltalk pin: number mode: mode

number
    ^number

high
    Smalltalk pin: number put: true

low
    Smalltalk pin: number put: false

value: aBoolean
    Smalltalk pin: number put: aBoolean

isHigh
    ^Smalltalk pinAt: number

isLow
    ^self isHigh not

toggle
    self value: self isHigh not
