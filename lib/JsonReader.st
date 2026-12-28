"Reads one text for Json.

Instance variables:
    text        The String to read.
    position    The index in text of the next character to read.
    depth       How many objects and lists have begun and not ended yet."!

Object subclass: #JsonReader
    instanceVariableNames: 'text position depth'!

!JsonReader methodsFor: 'reading'!
read: aString
    "Answer what is written in aString, which can have nothing else behind it."

    | value |
    text := aString.
    position := 1.
    depth := 0.
    value := self readValue.
    self skipSpaces.
    self next isNil ifFalse: [self fail: 'expected the end'].
    ^value.! !

!JsonReader methodsFor: 'values'!
readValue

    | character |
    self skipSpaces.
    character := self next.
    character = ${ ifTrue: [^self nested: [self readObject]].
    character = $[ ifTrue: [^self nested: [self readList]].
    character = $" ifTrue: [^self readString].
    (character = $- or: [self isAtDigit]) ifTrue: [^self readNumber].
    (self skipWord: 'true') ifTrue: [^true].
    (self skipWord: 'false') ifTrue: [^false].
    (self skipWord: 'null') ifTrue: [^nil].
    self fail: 'expected a value'.!

readObject

    | object key start |
    object := Dictionary new.
    self skip: ${.
    (self skipIfNext: $}) ifTrue: [^object].

    [self skipSpaces.
    self next = $" ifFalse: [self fail: 'expected a key in double quotes'].
    start := position.
    key := self readString.
    (object includesKey: key) ifTrue: [
        position := start.
        self fail: 'the key ' , key printString , ' is there already'].
    self skip: $:.
    object at: key put: self readValue.
    self skipIfNext: $,] whileTrue.
    self skip: $} or: $,.
    ^object.!

readList

    | list count |
    list := Array new: 4.
    count := 0.
    self skip: $[.
    (self skipIfNext: $]) ifTrue: [^#()].

    [count = list size ifTrue: [
        list := (Array new: count * 2) replaceFrom: 1 to: count with: list startingAt: 1].
    count := count + 1.
    list at: count put: self readValue.
    self skipIfNext: $,] whileTrue.
    self skip: $] or: $,.
    ^list copyFrom: 1 to: count.!

readNumber
    "What asNumber takes is not quite the same: JSON also has 1E3 and 1e+3, but not 007.
    And it makes a Float of an integer that is too large, which is not what was meant."

    | start number value isInteger |
    start := position.
    isInteger := true.
    self next = $- ifTrue: [position := position + 1].
    self next = $0 ifTrue: [position := position + 1] ifFalse: [self skipDigits].
    self next = $. ifTrue: [
        isInteger := false.
        position := position + 1.
        self skipDigits].
    number := text copyFrom: start to: position - 1.

    (self next = $e or: [self next = $E]) ifTrue: [
        | exponent |
        isInteger := false.
        position := position + 1.
        exponent := position.
        self next = $-
            ifTrue: [position := position + 1]
            ifFalse: [self next = $+ ifTrue: [exponent := position := position + 1]].
        self skipDigits.
        number := number , 'e' , (text copyFrom: exponent to: position - 1)].

    value := number asNumber.
    (value isNil or: [isInteger and: [value isInteger not]]) ifTrue: [
        position := start.
        self fail: 'this number is too large'].
    ^value.! !

!JsonReader methodsFor: 'strings'!
readString
    "Most strings have nothing special in them, and are copied at once."

    | result start character |
    result := ''.
    position := position + 1.
    start := position.
    [(character := self next) = $"] whileFalse: [
        character isNil ifTrue: [self fail: 'the string has no end'].
        character value < 32 ifTrue: [self fail: 'the string has no end in this line'].
        character = $\ ifTrue: [
            result := result , (text copyFrom: start to: position - 1) , self readEscape.
            start := position]
        ifFalse: [position := position + 1]].
    position := position + 1.
    ^result , (text copyFrom: start to: position - 2).!

readEscape
    "Answer a String with what a backslash and the characters behind it stand for."

    | index |
    position := position + 1.
    self next = $u ifTrue: [^self readUnicode].
    index := self next isNil ifTrue: [0] ifFalse: ['"\/bfnrt' indexOf: self next].
    index = 0 ifTrue: [self fail: 'there is nothing like this behind a backslash'].
    position := position + 1.
    ^String with: (#(34 92 47 8 12 10 13 9) at: index) asCharacter.!

readUnicode
    "Characters above 16rFFFF are written as two numbers, of 10 bits each."

    | code low |
    code := self readFourHexDigits.
    (code between: 16rD800 and: 16rDBFF) ifFalse: [^self utf8: code].
    (self next = $\ and: [position := position + 1. self next = $u]) ifFalse: [self failSurrogate].
    low := self readFourHexDigits.
    (low between: 16rDC00 and: 16rDFFF) ifFalse: [self failSurrogate].
    ^self utf8: (code - 16rD800 bitShift: 10) + (low - 16rDC00) + 16r10000.!

readFourHexDigits
    "They are behind a u, which is next."

    | number |
    number := 0.
    4 timesRepeat: [
        | digit |
        position := position + 1.
        digit := self next isNil ifTrue: [0] ifFalse: ['0123456789abcdefABCDEF' indexOf: self next].
        digit = 0 ifTrue: [self fail: 'expected 4 hexadecimal digits'].
        number := number * 16 + (digit > 16 ifTrue: [digit - 7] ifFalse: [digit - 1])].
    position := position + 1.
    ^number.!

utf8: code
    "Answer the character with this Unicode number as a String, in 1 to 4 bytes."

    | bytes first rest |
    code < 16r80 ifTrue: [^String with: code asCharacter].
    (code between: 16rDC00 and: 16rDFFF) ifTrue: [self failSurrogate].
    bytes := code < 16r800 ifTrue: [2] ifFalse: [code < 16r10000 ifTrue: [3] ifFalse: [4]].
    first := #(0 16rC0 16rE0 16rF0) at: bytes.
    rest := String new: bytes.
    bytes to: 2 by: -1 do: [:i |
        rest at: i put: (((code bitShift: (bytes - i) * -6) bitAnd: 16r3F) + 16r80) asCharacter].
    ^rest at: 1 put: ((code bitShift: (bytes - 1) * -6) + first) asCharacter; yourself.! !

!JsonReader methodsFor: 'characters'!
next
    "Answer the next character, without going on, or nil at the end."

    ^position > text size ifTrue: [nil] ifFalse: [text at: position].!

isAtDigit

    ^self next notNil and: [self next value between: $0 value and: $9 value].!

skipDigits
    "There has to be one at least."

    self isAtDigit ifFalse: [self fail: 'expected a digit'].
    [self isAtDigit] whileTrue: [position := position + 1].!

skipSpaces
    "And also tabs and the ends of lines."

    [self next notNil and: [#(32 10 13 9) includes: self next value]] whileTrue: [
        position := position + 1].!

skipWord: aString
    "Answer whether aString is next, and go on behind it if so."

    | end |
    end := position + aString size - 1.
    (end <= text size and: [(text copyFrom: position to: end) = aString]) ifFalse: [^false].
    position := end + 1.
    ^true.!

skipIfNext: aCharacter
    "Answer whether aCharacter is next, after spaces, and go on behind it if so."

    self skipSpaces.
    self next = aCharacter ifFalse: [^false].
    position := position + 1.
    ^true.!

skip: aCharacter

    (self skipIfNext: aCharacter) ifFalse: [self fail: 'expected ' , (String with: aCharacter)].!

skip: aCharacter or: another
    "Skip aCharacter. another has been tried before, and is only for the message."

    (self skipIfNext: aCharacter) ifFalse: [
        self fail: 'expected ' , (String with: another) , ' or ' , (String with: aCharacter)].! !

!JsonReader methodsFor: 'private'!
nested: aBlock

    | value |
    depth = Json depthLimit ifTrue: [self fail: 'nested too deeply'].
    depth := depth + 1.
    value := aBlock value.
    depth := depth - 1.
    ^value.!

failSurrogate

    self fail: 'half of a character is missing'.!

fail: aString
    "Say what is wrong, and where."

    | line column |
    line := column := 1.
    1 to: position - 1 do: [:i |
        (text at: i) value = 10
            ifTrue: [line := line + 1. column := 1]
            ifFalse: [column := column + 1]].
    self error: 'line ' , line printString , ', column ' , column printString , ': ' , aString.! !
