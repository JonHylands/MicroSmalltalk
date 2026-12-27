"A BNO085 on pin C7 of an STM32F405, where Crawler has it. At the prompt: Imu attitude,
Imu show."!

Object subclass: #Main
    instanceVariableNames: ''!

Smalltalk at: #Imu put: nil!

!Main class methodsFor: 'startup'!
start
    Imu := BNO085 tx: #C6 rx: #C7! !
