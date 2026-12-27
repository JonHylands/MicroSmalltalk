"Device 140, on the pins B6 and B7 of an STM32F405, as in Crawler. It shows how long it has
run, and lets the bus switch the LED."!

Object subclass: #Main
    instanceVariableNames: ''!

Smalltalk at: #Device put: nil!

!Main class methodsFor: 'startup'!
start
    self startOn: (UART tx: #B6 rx: #B7 baud: 921600) led: (Pin output: #B2)!

startOn: aUART led: aPin
    Device := BioloidDevice on: aUART id: 140 size: 80.
    Device shortAt: 0 put: 17165; at: 2 put: 2; at: 3 put: 140.
    Device allowWriting: 25 to: 25.
    Device onWrite: [:address :count | aPin value: (Device at: 25) > 0].
    Timer every: 20 ms do: [
        Device longAt: 52 put: Smalltalk milliseconds.
        Device shortAt: 56 put: (Device shortAt: 56) + 1].
    Device start! !
