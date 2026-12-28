!SystemDictionary methodsFor: 'time'!
millisecondsSince: anInteger
    "anInteger is an earlier answer of milliseconds. That begins again at 0 after 12 days, which
    does not matter here, except that no time is longer than that."
    ^self milliseconds - anInteger bitAnd: 1073741823! !
