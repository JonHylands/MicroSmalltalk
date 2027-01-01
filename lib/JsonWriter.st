"Writes one text for Json. Each entry of an object has a line of its own. So does each element of a
list, unless all of them are simple: those lists stay on one line.

Instance variables:
    text     A String with what has been written, and then room for more.
    count    How many characters of text are in use.
    depth    How many objects and lists have begun and not ended yet.
    isShort  Whether to leave out all spaces and new lines."!

Object subclass: #JsonWriter
    instanceVariableNames: 'text count depth isShort'!

!JsonWriter methodsFor: 'writing'!
write: anObject
    "Answer a String with anObject as JSON, and the end of a line."

    ^self write: anObject short: false.!

writeLine: anObject
    "Answer a String with anObject as JSON, as short as it can be and without the end of a line."

    ^self write: anObject short: true.!

write: anObject short: aBoolean

    text := String new: 100.
    count := 0.
    depth := 0.
    isShort := aBoolean.
    self
        writeValue: anObject;
        newLineFor: 0.
    ^text copyFrom: 1 to: count.! !

!JsonWriter methodsFor: 'values'!
writeValue: anObject

    anObject isNil ifTrue: [^self put: 'null'].
    (anObject == true or: [anObject == false]) ifTrue: [^self put: anObject printString].
    anObject isNumber ifTrue: [^self put: anObject printString].
    (anObject isKindOf: String) ifTrue: [^self writeString: anObject].
    (anObject isKindOf: Dictionary) ifTrue: [^self nested: [self writeObject: anObject]].
    (anObject isKindOf: Array) ifTrue: [^self nested: [self writeList: anObject]].
    self error: anObject printString , ' cannot be written as JSON'.!

writeObject: aDictionary

    | isFirst |
    aDictionary isEmpty ifTrue: [^self put: '{}'].
    isFirst := true.
    self put: '{'.
    aDictionary keysAndValuesDo: [:key :value |
        isFirst ifFalse: [self put: ','].
        isFirst := false.
        self
            newLineFor: depth;
            writeKey: key;
            writeValue: value].
    self
        newLineFor: depth - 1;
        put: '}'.!

writeKey: aString

    (aString isKindOf: String) ifFalse: [
        self error: 'the key ' , aString printString , ' is not a String'].
    self
        writeString: aString;
        put: (isShort ifTrue: [':'] ifFalse: [': ']).!

writeList: anArray

    (anArray allSatisfy: [:each | self isSimple: each]) ifTrue: [
        self put: '['.
        anArray do: [:each | self writeValue: each] separatedBy: [self put: (isShort ifTrue: [','] ifFalse: [', '])].
        ^self put: ']'].
    self
        put: '[';
        newLineFor: depth.
    anArray
        do: [:each | self writeValue: each]
        separatedBy: [self put: ','; newLineFor: depth].
    self
        newLineFor: depth - 1;
        put: ']'.!

writeString: aString

    | start |
    self put: '"'.
    start := 1.
    1 to: aString size do: [:i |
        (self mustEscape: (aString at: i)) ifTrue: [
            self
                put: aString from: start to: i - 1;
                writeEscape: (aString at: i) value.
            start := i + 1]].
    self
        put: aString from: start to: aString size;
        put: '"'.!

writeEscape: code

    | index |
    index := #(34 92 8 12 10 13 9) indexOf: code.
    index > 0 ifTrue: [^self put: '\'; put: '"\bfnrt' from: index to: index].
    self
        put: '\u00';
        put: (code < 16 ifTrue: ['0'] ifFalse: ['1']);
        put: '0123456789abcdef' from: code \\ 16 + 1 to: code \\ 16 + 1.! !

!JsonWriter methodsFor: 'testing'!
isSimple: anObject
    "Is this short enough to share a line?"

    ^((anObject isKindOf: Dictionary) or: [anObject isKindOf: Array]) not.!

mustEscape: aCharacter

    ^aCharacter value < 32 or: [aCharacter = $" or: [aCharacter = $\]].! !

!JsonWriter methodsFor: 'private'!
nested: aBlock

    depth = Json depthLimit ifTrue: [self error: 'nested too deeply for JSON'].
    depth := depth + 1.
    aBlock value.
    depth := depth - 1.!

newLineFor: level
    "Begin a line for something that is inside this many objects and lists."

    isShort ifTrue: [^self].
    self put: (String with: 10 asCharacter).
    level timesRepeat: [self put: '    '].!

put: aString

    self put: aString from: 1 to: aString size.!

put: aString from: start to: stop
    "Add these characters to the text, which grows if it is full."

    | end |
    end := count + stop - start + 1.
    end > text size ifTrue: [
        text := (String new: end * 2) replaceFrom: 1 to: count with: text startingAt: 1].
    text replaceFrom: count + 1 to: end with: aString startingAt: start.
    count := end.! !
