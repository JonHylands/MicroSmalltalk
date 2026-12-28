!SystemDictionary methodsFor: 'time'!
millisecondsSince: anInteger
    "Answer how long ago it was that milliseconds answered anInteger. milliseconds begins again at 0
    after 12 days. That does not matter here, except that no time can be longer than that."

    ^self milliseconds - anInteger bitAnd: 1073741823.! !
