"Makes the ids of Bluetooth services and characteristics. An id is written as a number if it is a standard
one, such as 16r180F for a battery, or as a String for those that everybody can invent:
'6E400001-B5A3-F393-E0A9-E50E24DCCA9E'. It becomes a ByteArray with 2 or 16 bytes, the last first."!

Object subclass: #BluetoothId
    instanceVariableNames: ''!

!BluetoothId class methodsFor: 'converting'!
from: anObject
    "Answer the ByteArray for a number or a String. A ByteArray stays as it is."

    (anObject isKindOf: Integer) ifTrue: [
        ^(ByteArray with: (anObject bitAnd: 255)) , (ByteArray with: anObject // 256)].
    (anObject isKindOf: ByteArray) ifTrue: [^anObject].
    ^self fromString: anObject.!

asString: bytes
    "Answer how people write the id with these bytes."

    | string |
    string := ''.
    bytes size to: 1 by: -1 do: [:i |
        string := string , (self digit: (bytes at: i) // 16) , (self digit: (bytes at: i) \\ 16).
        (bytes size = 16 and: [#(13 11 9 7) includes: i]) ifTrue: [string := string , '-']].
    ^string.! !

!BluetoothId class methodsFor: 'private'!
fromString: aString

    | bytes digits code |
    bytes := ByteArray new: 16.
    digits := 0.
    aString do: [:each |
        each = $- ifFalse: [
            code := self valueOf: each.
            digits = 32 ifTrue: [^self failWith: aString].
            digits := digits + 1.
            bytes at: 16 - (digits - 1 // 2) put: (bytes at: 16 - (digits - 1 // 2)) * 16 + code]].
    ^digits = 32 ifTrue: [bytes] ifFalse: [self failWith: aString].!

valueOf: aCharacter
    "Answer the number that a hexadecimal digit means."

    | code |
    code := aCharacter value.
    (code between: 48 and: 57) ifTrue: [^code - 48].
    (code between: 65 and: 70) ifTrue: [^code - 55].
    (code between: 97 and: 102) ifTrue: [^code - 87].
    ^self failWith: (String with: aCharacter).!

digit: anInteger

    ^'0123456789ABCDEF' copyFrom: anInteger + 1 to: anInteger + 1.!

failWith: aString

    ^self error: aString printString , ' is no Bluetooth id'.! !
