"A VL53L1X on SCL B10 and SDA B11 of an STM32F405. At the prompt: Range distance."!

Object subclass: #Main
    instanceVariableNames: ''!

Smalltalk at: #Range put: nil!

!Main class methodsFor: 'startup'!
start
    "Also finds it if it is connected later."
    Range := VL53L1X on: (I2C scl: #B10 sda: #B11).
    [Range start] on: DeviceError do: [:e | Smalltalk wait: 1000. e retry].
    Timer every: 10 ms do: [Range update]! !
