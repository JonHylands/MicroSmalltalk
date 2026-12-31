"What an EspNow has received.

Instance variables:
    bytes       A ByteArray with the contents.
    sender      The address of the board that sent it, a ByteArray with six bytes.
    strength    Of the signal, in dBm.
    isForAll    Whether it was sent to all boards, not only to this one."!

Object subclass: #EspNowMessage
    instanceVariableNames: 'bytes sender strength isForAll'!

!EspNowMessage class methodsFor: 'instance creation'!
from: anArray

    ^self new initialize: anArray; yourself.! !

!EspNowMessage methodsFor: 'initialization'!
initialize: anArray

    bytes := anArray at: 1.
    sender := anArray at: 2.
    strength := anArray at: 3.
    isForAll := anArray at: 4.! !

!EspNowMessage methodsFor: 'accessing'!
bytes

    ^bytes.!

asString
    "Answer the contents as a String."

    ^(String new: bytes size) replaceFrom: 1 to: bytes size with: bytes startingAt: 1; yourself.!

sender

    ^sender.!

strength

    ^strength.! !

!EspNowMessage methodsFor: 'testing'!
isForAll

    ^isForAll.! !
