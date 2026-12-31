"What a UdpSocket has received.

Instance variables:
    bytes      A ByteArray with the contents.
    address    Where it is from, as a String such as '192.168.1.20'.
    port       The port there."!

Object subclass: #UdpPacket
    instanceVariableNames: 'bytes address port'!

!UdpPacket class methodsFor: 'instance creation'!
from: anArray

    ^self new initialize: anArray; yourself.! !

!UdpPacket methodsFor: 'initialization'!
initialize: anArray

    bytes := anArray at: 1.
    address := anArray at: 2.
    port := anArray at: 3.! !

!UdpPacket methodsFor: 'accessing'!
bytes

    ^bytes.!

asString
    "Answer the contents as a String."

    ^(String new: bytes size) replaceFrom: 1 to: bytes size with: bytes startingAt: 1; yourself.!

address

    ^address.!

port

    ^port.! !
