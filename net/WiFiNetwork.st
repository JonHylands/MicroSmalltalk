"A network that WiFi has found.

Instance variables:
    name            A String.
    strength        Of the signal, in dBm: -40 is very good, and -85 hardly enough.
    channel         From 1 to 13.
    isOpen          Whether it needs no password.
    macAddress      A ByteArray with the six bytes of the hardware address."!

Object subclass: #WiFiNetwork
    instanceVariableNames: 'name strength channel isOpen macAddress'!

!WiFiNetwork class methodsFor: 'instance creation'!
from: anArray

    ^self new initialize: anArray; yourself.! !

!WiFiNetwork methodsFor: 'initialization'!
initialize: anArray

    name := anArray at: 1.
    strength := anArray at: 2.
    channel := anArray at: 3.
    isOpen := anArray at: 4.
    macAddress := anArray at: 5.! !

!WiFiNetwork methodsFor: 'accessing'!
name

    ^name.!

strength

    ^strength.!

channel

    ^channel.!

macAddress

    ^macAddress.! !

!WiFiNetwork methodsFor: 'testing'!
isOpen

    ^isOpen.! !

!WiFiNetwork methodsFor: 'printing'!
printString

    ^name printString , ' (' , strength printString , ' dBm, channel ' , channel printString , ')'.! !
