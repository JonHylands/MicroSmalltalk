"An AMOLED display with the chip SH8601, such as the one with 368 x 448 pixels of the Waveshare ESP32-S3-Touch-AMOLED-1.8, version 1. See
QuadDisplay. There is no light behind it: each pixel shines by itself, and black ones need no power."!

QuadDisplay subclass: #SH8601
    instanceVariableNames: ''!

!SH8601 class methodsFor: 'constants'!
setup
    "Brightness can be set, and is 0 until the picture is there."

    ^#[16r53 1 16r20 16r51 1 0].!

columnGroup

    ^2.!

lineGroup

    ^2.! !

!SH8601 methodsFor: 'running'!
brightness: percent

    self command: 16r51 with: (ByteArray with: percent * 255 // 100).! !
