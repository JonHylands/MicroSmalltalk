"An ICM20948 on SCL 9 and SDA 8 of a TinyS3. At the prompt: Imu acceleration, Imu show."!

Object subclass: #Main
    instanceVariableNames: ''!

Smalltalk at: #Imu put: nil!

!Main class methodsFor: 'startup'!
start
    "Also finds it if it is connected later."
    [Imu := ICM20948 on: (I2C scl: 9 sda: 8). Imu calibrate]
        on: DeviceError
        do: [:e | Smalltalk wait: 1000. e retry]! !
