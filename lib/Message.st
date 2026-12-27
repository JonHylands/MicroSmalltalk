extend: Message

selector
    ^selector

arguments
    ^arguments

sendTo: anObject
    ^anObject perform: selector withArguments: arguments
