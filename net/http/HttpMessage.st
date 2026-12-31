"What HTTP requests and responses have in common: headers and a body.

Instance variables:
    headers    A Dictionary. The names are in lower case, such as 'content-type'.
    body       A String. Text is in UTF-8, as it came."!

Object subclass: #HttpMessage
    instanceVariableNames: 'headers body'!

!HttpMessage class methodsFor: 'instance creation'!
new

    ^super new initialize; yourself.! !

!HttpMessage class methodsFor: 'constants'!
lineEnd
    "Answer what is at the end of each line: a carriage return and a line feed."

    ^(String with: 13 asCharacter) , (String with: 10 asCharacter).! !

!HttpMessage class methodsFor: 'converting'!
encode: aString
    "Answer aString as it has to be in a query, with %20 for a space, for example."

    | parts from code |
    parts := ''.
    from := 1.
    1 to: aString size do: [:i |
        code := (aString at: i) value.
        (self isPlain: code) ifFalse: [
            parts := parts , (aString copyFrom: from to: i - 1) , '%'
                , (self hexDigit: code // 16) , (self hexDigit: code \\ 16).
            from := i + 1]].
    ^parts , (aString copyFrom: from to: aString size).!

decode: aString
    "Answer what aString means, which is encoded as in a query. A % without two hexadecimal digits stays
    as it is."

    | result size i code high low |
    result := String new: aString size.
    size := 0.
    i := 1.
    [i <= aString size] whileTrue: [
        code := (aString at: i) value.
        code = 43 ifTrue: [code := 32]. "a + is a space"
        (code = 37 and: [i + 2 <= aString size]) ifTrue: [
            high := self valueOfHexDigit: (aString at: i + 1).
            low := self valueOfHexDigit: (aString at: i + 2).
            (high notNil and: [low notNil]) ifTrue: [
                code := high * 16 + low.
                i := i + 2]].
        size := size + 1.
        result at: size put: code asCharacter.
        i := i + 1].
    ^result copyFrom: 1 to: size.!

lowercase: aString
    "Answer aString with small letters."

    ^aString collect: [:each |
        (each value between: 65 and: 90) ifTrue: [(each value + 32) asCharacter] ifFalse: [each]].!

trim: aString
    "Answer aString without the spaces around it."

    | first last |
    first := 1.
    last := aString size.
    [first <= last and: [(aString at: first) value <= 32]] whileTrue: [first := first + 1].
    [last >= first and: [(aString at: last) value <= 32]] whileTrue: [last := last - 1].
    ^aString copyFrom: first to: last.! !

!HttpMessage class methodsFor: 'private'!
isPlain: code
    "Answer whether a query can have this character as it is: a letter, a digit, or one of - . _ ~"

    ^(code between: 97 and: 122) or: [(code between: 65 and: 90) or: [(code between: 48 and: 57)
        or: [code = 45 or: [code = 46 or: [code = 95 or: [code = 126]]]]]].!

hexDigit: anInteger

    ^'0123456789ABCDEF' copyFrom: anInteger + 1 to: anInteger + 1.!

valueOfHexDigit: aCharacter
    "Answer the number that a hexadecimal digit means, or nil if it is none."

    | code |
    code := aCharacter value.
    (code between: 48 and: 57) ifTrue: [^code - 48].
    (code between: 65 and: 70) ifTrue: [^code - 55].
    ^(code between: 97 and: 102) ifTrue: [code - 87].! !

!HttpMessage methodsFor: 'initialization'!
initialize

    headers := Dictionary new.
    body := ''.! !

!HttpMessage methodsFor: 'accessing'!
headers

    ^headers.!

header: name
    "Answer the String that a header has, or nil. It does not matter if letters of name are small."

    ^headers at: (HttpMessage lowercase: name) ifAbsent: [nil].!

header: name put: aString

    headers at: (HttpMessage lowercase: name) put: aString asString.!

body

    ^body.!

body: aString
    "Set the body, which can be a ByteArray as well."

    body := aString.!

contentType

    ^self header: 'content-type'.!

json
    "Answer the object that the body describes: see Json read:."

    ^Json read: body.!

json: anObject
    "Set the body so that it describes anObject: see Json write:."

    self header: 'Content-Type' put: 'application/json'.
    body := Json write: anObject.! !

!HttpMessage methodsFor: 'writing'!
writeTo: aSocket startingWith: line
    "Send the first line, the headers and the body."

    | parts end |
    end := HttpMessage lineEnd.
    self header: 'Content-Length' put: body size printString.
    self header: 'Connection' put: 'close'.
    parts := line , end.
    headers keysAndValuesDo: [:name :value |
        "A line end in there would make another header of the rest."
        ((value indexOf: 13 asCharacter) + (value indexOf: 10 asCharacter)) > 0 ifTrue: [
            ^self error: 'a header has to be a single line'].
        parts := parts , name , ': ' , value , end].
    aSocket write: parts , end.
    aSocket write: body.! !

!HttpMessage methodsFor: 'reading'!
readHeadersFrom: aSocket
    "Read lines until an empty one. It is a DeviceError if there are more than 100."

    | line colon |
    100 timesRepeat: [
        line := aSocket nextLine.
        line isEmpty ifTrue: [^self].
        colon := line indexOf: $:.
        colon > 1 ifTrue: [
            self
                header: (line copyFrom: 1 to: colon - 1)
                put: (HttpMessage trim: (line copyFrom: colon + 1 to: line size))]].
    ^DeviceError signal: 'there are too many headers'.!

readBodyFrom: aSocket upTo: limit
    "Read the body, in the way that the headers say. It is a DeviceError if it is longer than limit."

    | size |
    (HttpMessage lowercase: ((self header: 'transfer-encoding') ifNil: [''])) = 'chunked'
        ifTrue: [^self readChunksFrom: aSocket upTo: limit].
    size := self header: 'content-length'.
    size isNil ifTrue: [^self readUnmeasuredFrom: aSocket upTo: limit].
    size := size asNumber.
    (size isKindOf: Integer) ifFalse: [^DeviceError signal: 'the length of the body is no number'].
    (size between: 0 and: limit) ifFalse: [^self failTooLong].
    body := self stringFrom: (aSocket next: size).!

readUnmeasuredFrom: aSocket upTo: limit
    "Nothing says how long the body is."

    body := ''.! !

!HttpMessage methodsFor: 'private'!
readChunksFrom: aSocket upTo: limit
    "Read a body that comes in pieces, each with its size in front, and 0 at the end."

    | size |
    body := ''.
    [size := self sizeIn: aSocket nextLine.
    size > 0] whileTrue: [
        body size + size > limit ifTrue: [^self failTooLong].
        body := body , (self stringFrom: (aSocket next: size)).
        aSocket nextLine].
    [aSocket nextLine isEmpty] whileFalse. "more headers, which nobody needs"!

sizeIn: line
    "Answer the hexadecimal number at the beginning of line."

    | size digit |
    size := 0.
    1 to: line size do: [:i |
        digit := HttpMessage valueOfHexDigit: (line at: i).
        digit isNil ifTrue: [
            i = 1 ifTrue: [^self failBroken].
            ^size].
        size > 1000000 ifTrue: [^self failTooLong].
        size := size * 16 + digit].
    line isEmpty ifTrue: [^self failBroken].
    ^size.!

stringFrom: bytes

    ^(String new: bytes size) replaceFrom: 1 to: bytes size with: bytes startingAt: 1; yourself.!

failTooLong

    ^DeviceError signal: 'the body is too long'.!

failBroken

    ^DeviceError signal: 'this is not proper HTTP'.! !
