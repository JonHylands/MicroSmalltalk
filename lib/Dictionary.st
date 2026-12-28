"Values that are found by their keys:

    config := Dictionary new.
    config at: 'speed' put: 40.
    config at: 'speed' ifAbsent: [20]

Keys are compared with =. A String and a Symbol are never equal, so 'speed' and #speed are two
different keys. A key must not change while it is in here.

The entries stay in the order in which their keys were first put. do: and the other messages for
Collections are about the values. Do not add or remove entries while going through them.

Instance variables:
    keys      An Array with the keys in order, and then room for more.
    values    An Array with the value of each key, at the same index.
    count     How many entries there are.
    slots     nil while there are few entries, which are searched one by one. Then an Array to
              find them by the hash of their key: the index of the entry, or nil. If another key
              has that slot already, it is in the next free one."!

Collection subclass: #Dictionary
    instanceVariableNames: 'keys values count slots'!

!Dictionary class methodsFor: 'instance creation'!
new
    "Answer an empty dictionary."

    ^self new: 4.!

new: capacity
    "Answer an empty dictionary with room for that many entries. It grows if there are more."

    ^super new initialize: capacity; yourself.! !

!Dictionary methodsFor: 'initialization'!
initialize: capacity

    keys := Array new: (capacity max: 1).
    values := Array new: keys size.
    count := 0.
    self rebuildSlots.! !

!Dictionary methodsFor: 'accessing'!
size

    ^count.!

at: key
    "Answer the value of key. It is an error if there is none."

    ^self at: key ifAbsent: [self error: 'there is no key ' , key printString].!

at: key ifAbsent: aBlock
    "Answer the value of key, or the value of aBlock if there is none."

    | index |
    index := self indexOf: key.
    ^index = 0 ifTrue: [aBlock value] ifFalse: [values at: index].!

at: key put: anObject
    "Make anObject the value of key, and answer it."

    | index |
    index := self indexOf: key.
    index = 0 ifTrue: [^self add: key value: anObject].
    ^values at: index put: anObject.!

at: key ifAbsentPut: aBlock
    "Answer the value of key. If there is none, it is the value of aBlock from now on."

    ^self at: key ifAbsent: [self at: key put: aBlock value].!

keys
    "Answer an Array with all keys, in order."

    ^keys copyFrom: 1 to: count.!

values
    "Answer an Array with the values, in the order of the keys."

    ^values copyFrom: 1 to: count.! !

!Dictionary methodsFor: 'testing'!
includesKey: key

    ^(self indexOf: key) > 0.! !

!Dictionary methodsFor: 'removing'!
removeKey: key
    "Remove key, and answer the value it had. It is an error if there is no such key."

    ^self removeKey: key ifAbsent: [self error: 'there is no key ' , key printString].!

removeKey: key ifAbsent: aBlock
    "Remove key, and answer the value it had, or the value of aBlock if there is no such key. This
    takes longer the more entries there are, because those behind it move up."

    | index value |
    index := self indexOf: key.
    index = 0 ifTrue: [^aBlock value].

    value := values at: index.
    {keys. values} do: [:each |
        each
            replaceFrom: index to: count - 1 with: each startingAt: index + 1;
            at: count put: nil].
    count := count - 1.
    self rebuildSlots.
    ^value.! !

!Dictionary methodsFor: 'enumerating'!
do: aBlock
    "Evaluate aBlock with each value."

    1 to: count do: [:index | aBlock value: (values at: index)].!

keysDo: aBlock

    1 to: count do: [:index | aBlock value: (keys at: index)].!

keysAndValuesDo: aBlock

    1 to: count do: [:index | aBlock value: (keys at: index) value: (values at: index)].!

collect: aBlock
    "Answer a dictionary with the same keys, and what aBlock answers for each value."

    | result |
    result := self class new: count.
    self keysAndValuesDo: [:key :value | result at: key put: (aBlock value: value)].
    ^result.!

select: aBlock
    "Answer a dictionary with the entries for whose value aBlock answers true."

    | result |
    result := self class new.
    self keysAndValuesDo: [:key :value |
        (aBlock value: value) ifTrue: [result at: key put: value]].
    ^result.!

reject: aBlock
    "Answer a dictionary with the entries for whose value aBlock answers false."

    ^self select: [:each | (aBlock value: each) not].! !

!Dictionary methodsFor: 'copying'!
copy
    "Answer a dictionary with the same keys and values. The values themselves are not copied."

    ^self collect: [:each | each].! !

!Dictionary methodsFor: 'comparing'!
= other
    "Two dictionaries are equal if they have the same keys with equal values, in any order."

    self == other ifTrue: [^true].
    (other class == self class and: [other size = count]) ifFalse: [^false].
    self keysAndValuesDo: [:key :value |
        (other at: key ifAbsent: [^false]) = value ifFalse: [^false]].
    ^true.!

hash
    "The order must not matter, and the sum has to stay a SmallInteger."

    | sum |
    sum := count.
    self keysDo: [:key | sum := sum + (key hash bitAnd: 16rFFFFF) bitAnd: 16rFFFFF].
    ^sum.! !

!Dictionary methodsFor: 'private'!
indexOf: key
    "Answer where key is, or 0 if it is not here."

    | slot index |
    slots isNil ifTrue: [
        1 to: count do: [:i | (keys at: i) = key ifTrue: [^i]].
        ^0].

    slot := key hash \\ slots size + 1.
    [(index := slots at: slot) isNil] whileFalse: [
        (keys at: index) = key ifTrue: [^index].
        slot := slot \\ slots size + 1].
    ^0.!

add: key value: anObject
    "Add an entry for a key that is not here yet."

    count = keys size ifTrue: [self grow].
    count := count + 1.
    keys at: count put: key.
    values at: count put: anObject.
    slots isNil ifFalse: [self fillSlotFor: count].
    ^anObject.!

grow
    "Make room for twice as many entries."

    keys := (Array new: count * 2) replaceFrom: 1 to: count with: keys startingAt: 1.
    values := (Array new: count * 2) replaceFrom: 1 to: count with: values startingAt: 1.
    self rebuildSlots.!

rebuildSlots
    "At least half of the slots stay free, so that a search soon comes to an end."

    keys size <= self fewEntries ifTrue: [
        slots := nil.
        ^self].
    slots := Array new: keys size * 2 + 1.
    1 to: count do: [:index | self fillSlotFor: index].!

fillSlotFor: index

    | slot |
    slot := (keys at: index) hash \\ slots size + 1.
    [(slots at: slot) isNil] whileFalse: [slot := slot \\ slots size + 1].
    slots at: slot put: index.!

fewEntries
    "Up to here, comparing the keys one by one is quick enough, and saves the memory for slots."

    ^8.! !
