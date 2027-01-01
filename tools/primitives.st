"What the methods do that are written in C, in src/prims.c. The browser shows this instead of
their source. It is only for people: nothing here is compiled or goes to a board. Each method of
the table in src/prims.c has to be here; tests/test_mstlink.py checks that."!

!ProtoObject methodsFor: 'comparing'!
== anObject
    "Answer whether this is the very same object, not just an equal one."!

identityHash
    "Answer a number for this object that stays the same as long as it lives. Another object may
    have the same one."! !

!ProtoObject methodsFor: 'accessing'!
class! !

!ProtoObject methodsFor: 'system'!
doesNotUnderstand: aMessage
    "The VM sends this if a message is not understood. It signals MessageNotUnderstood. A class can
    have its own, to do something else with aMessage."!

become: anObject
    "Exchange the two objects: everything that refers to one of them refers to the other from now
    on. Classes, symbols, processes, semaphores, integers and characters cannot do this."! !

!ProtoObject methodsFor: 'reflection'!
instVarAt: index
    "Answer the instance variable with that position, whatever the class says about it. Inherited
    ones come first, and the elements of an Array, if this is something like that, last. See
    allInstVarNames."!

instVarAt: index put: anObject
    "Set an instance variable, and answer anObject. Nothing checks whether the methods of this object
    can live with that. Classes, processes, semaphores and blocks refuse it, since the VM relies on
    their variables, and so does the context of an exception."! !

!Object methodsFor: 'comparing'!
= anObject
    "Answer whether the two are equal. Here that means the very same object; a class for which
    something else counts has its own, and its own hash."!

hash
    "Answer a number that is the same for all objects that are equal."! !

!Object methodsFor: 'accessing'!
size
    "Answer how many indexed elements there are, or 0 if this object has none."!

at: index
    "Answer the element at index. The first is 1. In a ByteArray it is a number from 0 to 255, and in
    a String a Character."!

at: index put: anObject
    "Store anObject at index, and answer it. The first is 1."! !

!Object methodsFor: 'reflection'!
basicSize
    "The same as size, for classes that have another one."!

basicAt: index
    "The same as at:, for classes that have another one."!

basicAt: index put: anObject
    "The same as at:put:, for classes that have another one."! !

!Object methodsFor: 'converting'!
-> anObject
    "Answer an Association with the receiver as its key and anObject as its value."! !

!Object methodsFor: 'printing'!
printString
    "Answer a String that describes the receiver, as the prompt shows it."! !

!Object methodsFor: 'sending messages'!
perform: aSymbol
    "Send the message aSymbol, which takes no arguments, and answer its value."!

perform: aSymbol with: anObject
    "Send the message aSymbol with one argument, and answer its value."!

perform: aSymbol with: first with: second
    "Send the message aSymbol with two arguments, and answer its value."!

perform: aSymbol with: first with: second with: third
    "Send the message aSymbol with three arguments, and answer its value."!

perform: aSymbol withArguments: anArray
    "Send the message aSymbol with the elements of anArray as its arguments, and answer its value."! !

!Object methodsFor: 'errors'!
error: aString
    "Signal an Error with aString as its description. If nobody handles it, the process stops."!

halt
    "Stop this process here and open it in the debugger. If no debugger is connected, this is an
    error."! !

!Behavior methodsFor: 'instance creation'!
new
    "Answer a new instance, with nil in its variables. It does not send initialize."!

new: size
    "Answer a new instance with size indexed elements. They are nil, 0 in a ByteArray, and the
    character with the code 0 in a String."!

basicNew
    "The same as new, for classes that have another one. Do not override this."!

basicNew: size
    "The same as new:, for classes that have another one. Do not override this."! !

!Behavior methodsFor: 'instances'!
allInstances
    "Answer an Array with all instances of this class, and not those of its subclasses. Integers,
    Floats and Characters are not among the objects that can be found. First everything that is not
    used any more is collected. For Array this also finds those that the system uses for itself;
    better not change them."! !

!Behavior methodsFor: 'methods'!
canUnderstand: aSymbol
    "Answer whether instances understand that message, by a method of this class or of a superclass."!

compile: aString
    "Compile the source of a method, and add it to this class or replace the old one. Answer its
    selector."!

>> aSymbol
    "Answer the CompiledMethod of that name. It is an error if this class does not define it
    itself."!

selectors
    "Answer an Array with the names of the methods that this class defines itself."!

removeSelector: aSymbol
    "Remove a method. It is an error if this class does not define it itself."! !

!Class methodsFor: 'subclass creation'!
subclass: aSymbol
    "Make a class of that name, a subclass of this one, without instance variables of its own. If it
    exists already, it keeps its variables and methods, and only its superclass changes."!

subclass: aSymbol instanceVariableNames: aString
    "Make a class of that name, a subclass of this one. aString has the names of its instance
    variables, with spaces in between. If it exists already, it is changed, and so are its
    instances: variables that are still there keep their values."! !

!CompiledMethod methodsFor: 'accessing'!
source
    "Answer the text of this method, or nil if it is written in C or was built without source."!

selector
    "Answer the name of this method, a Symbol."!

methodClass
    "Answer the class that has this method."! !

!SystemDictionary methodsFor: 'classes'!
allClasses
    "Answer an Array with all classes, in no particular order."! !

!SmallInteger methodsFor: 'arithmetic'!
+ aNumber
    "Integers go from -1073741824 to 1073741823. It is an error if the sum is outside of that; use
    Floats for such numbers."!

- aNumber!

* aNumber!

/ aNumber
    "Answer an integer if the division comes out even, and otherwise a Float: there are no
    Fractions."!

// aNumber
    "Divide and round down, also below 0: -7 // 2 is -4."!

\\ aNumber
    "Answer what is left over by //. It has the sign of aNumber: -7 \\ 2 is 1."!

quo: anInteger
    "Divide and round towards 0: -7 quo: 2 is -3."!

rem: anInteger
    "Answer what is left over by quo:. It has the sign of the receiver: -7 rem: 2 is -1."! !

!SmallInteger methodsFor: 'comparing'!
= anObject
    "An integer and a Float are equal if they have the same value."!

< aNumber!

> aNumber!

<= aNumber!

>= aNumber! !

!SmallInteger methodsFor: 'bits'!
bitAnd: anInteger
    "Answer the bits that are set in both numbers."!

bitOr: anInteger
    "Answer the bits that are set in at least one of the numbers."!

bitXor: anInteger
    "Answer the bits that are set in just one of the numbers."!

bitShift: anInteger
    "Move the bits to the left by that many places, or to the right if it is negative. It is an error
    if the result is too large."! !

!SmallInteger methodsFor: 'converting'!
asFloat
    "Answer the nearest Float. Those have about 7 digits, so a large integer loses its last ones."!

asCharacter
    "Answer the Character with this Unicode code."! !

!SmallInteger methodsFor: 'printing'!
printShowingDecimalPlaces: places
    "Answer a String with that many digits after the point, from 0 to 9."! !

!Float methodsFor: 'arithmetic'!
+ aNumber!

- aNumber!

* aNumber!

/ aNumber!

// aNumber
    "Divide and round down, also below 0."!

\\ aNumber
    "Answer what is left over by //. It has the sign of aNumber."! !

!Float methodsFor: 'comparing'!
= anObject
    "An integer and a Float are equal if they have the same value."!

hash
    "Answer the same number as an integer that is equal."!

< aNumber!

> aNumber!

<= aNumber!

>= aNumber! !

!Float methodsFor: 'rounding'!
truncated
    "Answer the integer on the side of 0: 2 for 2.7, and -2 for -2.7."!

floor
    "Answer the next integer below: 2 for 2.7, and -3 for -2.7."!

ceiling
    "Answer the next integer above: 3 for 2.2, and -2 for -2.7."!

rounded
    "Answer the nearest integer. A half goes away from 0: 3 for 2.5, and -3 for -2.5."! !

!Float methodsFor: 'mathematics'!
sqrt
    "Answer the square root. It is an error if the receiver is negative."!

sin
    "Answer the sine of an angle in radians."!

cos
    "Answer the cosine of an angle in radians."!

tan
    "Answer the tangent of an angle in radians."!

arcSin
    "Answer the angle, in radians, with this sine."!

arcCos
    "Answer the angle, in radians, with this cosine."!

arcTan
    "Answer the angle, in radians, with this tangent."!

arcTan: x
    "Answer the angle, in radians, to the point x, y, where the receiver is y. Unlike arcTan, this
    can tell all directions apart: it goes from minus pi to pi."!

exp
    "Answer e to the power of the receiver."!

ln
    "Answer the natural logarithm. It is an error if the receiver is not above 0."!

raisedTo: aNumber
    "Answer the receiver to the power of aNumber."! !

!Float methodsFor: 'printing'!
printShowingDecimalPlaces: places
    "Answer a String with that many digits after the point, from 0 to 9."! !

!Character methodsFor: 'accessing'!
value
    "Answer the Unicode code of this character."! !

!ArrayedCollection methodsFor: 'copying'!
, aCollection
    "Answer a new collection with the elements of the receiver, and then those of aCollection, which
    has to be of a similar kind."!

replaceFrom: start to: stop with: aCollection startingAt: first
    "Copy elements from aCollection, from first on, into the receiver, from start to stop. The two can
    be the same collection."! !

!ByteArray methodsFor: 'comparing'!
= anObject
    "Answer whether anObject is a ByteArray with the same bytes."!

hash
    "Answer a number that is the same for all ByteArrays with the same bytes."! !

!ByteArray methodsFor: 'searching'!
indexOf: aByte from: start
    "Answer where aByte is for the first time, not counting what is before start, or 0 if it is not
    there."! !

!ByteArray methodsFor: 'arithmetic'!
sumFrom: start to: stop
    "Answer the sum of the bytes from start to stop, such as for a checksum."! !

!String methodsFor: 'comparing'!
= anObject
    "Answer whether anObject is a String with the same characters. A Symbol is never equal to a
    String."!

hash
    "Answer a number that is the same for all Strings with the same characters."! !

!String methodsFor: 'converting'!
asNumber
    "Answer the number that is written here, an integer or a Float, or nil if it is none. Spaces
    around it do not matter."!

asSymbol
    "Answer the one Symbol with these characters."! !

!Symbol methodsFor: 'converting'!
asString
    "Answer a String with the same characters, which can be changed."! !

!BlockClosure methodsFor: 'evaluating'!
value
    "Evaluate this block, which takes no arguments, and answer the value of its last statement."!

value: anObject
    "Evaluate this block with one argument."!

value: first value: second
    "Evaluate this block with two arguments."!

value: first value: second value: third
    "Evaluate this block with three arguments."!

value: first value: second value: third value: fourth
    "Evaluate this block with four arguments."!

valueWithArguments: anArray
    "Evaluate this block with the elements of anArray as its arguments."! !

!BlockClosure methodsFor: 'accessing'!
numArgs
    "Answer how many arguments this block takes."! !

!BlockClosure methodsFor: 'scheduling'!
newProcess
    "Answer a process that will evaluate this block. It does not begin before resume is sent."! !

!BlockClosure methodsFor: 'unwinding'!
unwindTo: frame id: id with: anObject
    "Go on with what ensure: or ifCurtailed: has interrupted. Only these two can send this."! !

!TranscriptStream methodsFor: 'writing'!
show: aString
    "Write aString where the prompt is, and in the Transcript of the browser."! !

!SystemDictionary methodsFor: 'memory'!
garbageCollect
    "Free the memory of all objects that nothing refers to any more. Answer how many bytes are free
    then. This also happens by itself when memory runs out."!

bytesFree
    "Answer how many bytes are free now, not counting what a garbage collection would free."!

objectCount
    "Answer how many objects there are, with those that nothing refers to any more."! !

!SystemDictionary methodsFor: 'time'!
milliseconds
    "Answer the time since the board started. It begins again at 0 after 12 days, so do not subtract
    such times: use millisecondsSince:."!

microseconds
    "Answer the time since the board started. It begins again at 0 after 18 minutes."!

wait: milliseconds
    "Hold up the process that sends this for that time. Other processes run meanwhile."!

waitForTick: period after: time
    "Wait for the next of the ticks that are period milliseconds apart, one of which was at time.
    Answer when it is. A Timer uses this to stay on time however long its block takes."! !

!SystemDictionary methodsFor: 'board'!
boardValueOf: aName
    "Answer a String with what the table of this board has for aName, or nil. Board at: is easier to
    use."!

boardTable
    "Answer the whole table of this board as a String."!

watchdog: milliseconds
    "Have the board restart if feedWatchdog is not sent for that long, or never if milliseconds is 0.
    Watchdog is easier to use."!

feedWatchdog
    "Tell the watchdog that the program still works. This does nothing if it was not started."!

crashAt: number
    "Answer a String about one of the times that the board restarted because of a crash or the
    watchdog, or nil if there were not so many. 1 is the oldest. See CrashLog."!

settingAt: aName
    "Answer the value that was saved in flash under aName, or nil if there is none. See Settings."!

settingAt: aName put: aValue
    "Save aValue in flash under aName, or remove what is there if it is nil. See Settings."!

settingName: number
    "Answer the name of a saved setting as a Symbol, or nil if there are not so many. The first is
    1."!

fileAt: aName
    "Answer the contents of a file in flash as a String, or nil if there is no such file. See File."!

fileSize: aName
    "Answer how many bytes are in a file, or nil if there is no such file."!

fileName: number
    "Answer the name of a file as a String, or nil if there are not so many. The first is 1."!

beginFile: aName with: aString
    "Begin to save aString, or a ByteArray, as the contents of a file. Answer a number for
    continueFile:with:from:, or nil if that is in the file already. See File."!

continueFile: number with: aString from: index
    "Save the next piece of aString, which begins at index. Answer where the piece after it begins, or
    nil if that was the last one. Only then does the file have the new contents."!

removeFile: aName
    "Remove a file, if it is there."! !

!SystemDictionary methodsFor: 'pins'!
pin: aPin mode: mode
    "Make aPin an input for mode 0, with a pull-up for 1 or a pull-down for 2, or an output for 3. Pin
    is easier to use."!

pin: aPin put: aBoolean
    "Drive an output high for true, and low for false."!

pinAt: aPin
    "Answer whether there is a high level on aPin now."!

neoPixels: aPin put: aByteArray
    "Send colors to a string of WS2812 LEDs: three bytes for each, green, red and blue. See NeoPixel."!

analogAt: aPin
    "Measure the voltage on aPin, and answer it as the chip does: from 0 to 4095. See AnalogInput."!

millivoltsAt: aPin
    "Measure the voltage on aPin, and answer it in millivolts."! !

!SystemDictionary methodsFor: 'pulses'!
pwm: aPin frequency: hertz nanoseconds: width
    "Have the hardware make pulses on aPin that are high for width nanoseconds, hertz times per
    second. With a frequency of 0 they end, and the pin stays low. See PWM."!

pulsesOn: aPin from: shortest to: longest
    "Have the hardware measure the pulses that arrive at aPin. Those that are shorter or longer than
    this, in microseconds, are ignored. See PulseInput."!

pulseAt: aPin within: milliseconds
    "Answer how long the last pulse on aPin was high, in microseconds, or nil if it is longer ago than
    that. pulsesOn:from:to: comes first."!

pulsePeriodAt: aPin within: milliseconds
    "Answer the time between the last two pulses on aPin, in microseconds, or nil if the last is
    longer ago than that."!

encoderOn: aPin and: anotherPin
    "Have the hardware count the edges of a quadrature encoder on these two pins, from 0 on. See
    Encoder."!

encoderAt: aPin
    "Answer the count of the encoder that has aPin as its first pin."!

encoderAt: aPin put: anInteger
    "Have the encoder that has aPin as its first pin go on counting from anInteger."! !

!SystemDictionary methodsFor: 'buses'!
i2c: connection hasDeviceAt: address
    "Answer whether a device on an I2C bus answers to address. connection is an Array with the clock
    pin, the data pin and the frequency. See I2C."!

i2c: connection address: address register: register write: bytes read: count
    "Send bytes to the I2C device at address, and then answer count bytes from it. register is sent
    first. It can be nil, and so can bytes. See I2C."!

i2cStart: anArray signal: aSemaphore
    "Have the hardware begin an I2C transfer, and signal aSemaphore when it has ended. anArray has the
    connection, the address, the register, the bytes and the count, as in
    i2c:address:register:write:read:. Answer the number of the bus, false if that is busy, or nil if
    the hardware cannot do this transfer. See I2C."!

i2cFinish: anInteger read: count
    "Answer the count bytes that the transfer on a bus has received, or nil if it has not ended yet. The
    bus is free afterwards. See I2C."!

socketOpen: anArray readable: aSemaphore writable: anotherSemaphore
    "Open a socket, and answer its number. anArray has its kind, a host or nil, and a port. The kinds are
    0 for TCP, 1 for TCP with encryption, 2 for UDP, and 3 only to look for the address of the host.
    Without a host it waits for others at the port. This does not wait: ask socketState: whether it is
    connected. The semaphores are signaled when something can be read or written that could not be
    before. See Socket."!

socketAccept: listener readable: aSemaphore writable: anotherSemaphore
    "Answer the number of a socket for the next one who has connected to a listening socket, or nil if there
    is nobody. See ServerSocket."!

socketState: socket
    "Answer true if a socket is open, nil if it is still connecting, and false if it is closed. It is a
    DeviceError if it could not connect."!

socket: socket read: count
    "Answer a ByteArray with what has arrived, but at most count bytes. Answer nil if there is nothing yet, and
    an empty one if the other end has closed the connection. This does not wait."!

socket: socket write: bytes from: start
    "Send bytes, from start on, as far as there is room. Answer how many it was. This does not wait."!

socketReceive: socket
    "Answer an Array with the bytes of the next UDP packet, the address where it is from, and the port, or nil if
    there is none. This does not wait."!

socket: socket send: bytes to: address port: port
    "Send a UDP packet. Answer false if there is no room for it yet. address has four numbers, as in
    '192.168.1.20'."!

socketEnds: socket
    "Answer an Array with the port of a socket at this end, and the address and the port of the other end."!

socketClose: socket
    "Close a socket. What was written is still sent."!

wifiMode: anInteger signal: aSemaphore
    "Switch the radio on as a station (1), as a network of its own (2) or both (3), or off (0). aSemaphore is
    signaled when anything about it changes. See WiFi."!

wifiJoin: name password: password
    "Begin to connect to a network, and again whenever that is lost. password can be nil. See WiFi."!

wifiHost: name password: password channel: channel
    "Offer a network with this name. password can be nil. See WiFi."!

wifiFixAddress: anArray
    "Use fixed addresses in the network that is joined next: that of the board, the mask, the gateway and
    the name server. nil means that the network decides."!

wifiLeave
    "Leave the network that was joined."!

wifiChannel: channel
    "Use this channel, from 1 to 13. A station that is connected cannot."!

wifiState
    "Answer #off, #idle, #connecting or #connected."!

wifiProblem
    "Answer a String that says why the last attempt to connect failed, or nil."!

wifiAddresses: aBoolean
    "Answer an Array with the address, the mask, the gateway, the name server, the hardware address, the channel,
    how many boards are connected to this one, and the signal strength in dBm. aBoolean says
    whether this is about the network of the board itself. Answer nil if that is off."!

wifiScan
    "Begin to look for networks."!

wifiFound
    "Answer an Array with the networks that were found, or nil while it is still looking. Each is an Array
    with its name, signal strength, channel, whether it needs no password, and hardware address."!

espNowArrived: aSemaphore sent: anotherSemaphore
    "Begin to use ESP-NOW, or end that with nil. The semaphores are signaled when a message has arrived, and when
    it is known what became of the last one that was sent. See EspNow."!

espNowPeer: address key: key add: aBoolean
    "Add a board that messages can be sent to, or remove it. address has 6 bytes, and key 16 or is nil."!

espNowSend: bytes to: address
    "Send up to 250 bytes to a board that was added. This does not wait: see espNowSent."!

espNowSent
    "Answer whether the last message has arrived, or nil if that is not known yet."!

espNowReceive
    "Answer an Array with the bytes of the next message, the address of the board that sent it, the signal
    strength, whether it was for everybody, and how many messages before it were lost for want of
    room. Answer nil if there is none. This does not wait."!

bluetoothStart: name services: anArray signal: aSemaphore
    "Switch Bluetooth on. anArray has {id. {{id. flags}. ...}} for each service: its characteristics, with 2 for
    read, 4 and 8 for write without and with an answer, 16 for notify, and 32 for indicate. An id has 2 or
    16 bytes, the last first. aSemaphore is signaled when bluetoothNext has something. See
    Bluetooth."!

bluetoothStop
    "Switch Bluetooth off."!

bluetoothNext
    "Answer an Array with the next thing that has happened: what, the number of the connection, a handle, a number,
    bytes, and how many were lost before it. Answer nil if there is nothing. This does not wait."!

bluetoothAddress
    "Answer a ByteArray with the six bytes of the address of this board and one for its kind, or nil if
    Bluetooth is off."!

bluetoothAdvertise: anArray
    "Let others find this board, or stop that with nil. anArray has the bytes to send, those for whoever asks for
    more, whether they can connect, and how many milliseconds are in between."!

bluetoothScan: milliseconds active: aBoolean
    "Look for others for that long, or stop if it is 0. aBoolean says whether to ask them for more."!

bluetoothConnectTo: address within: milliseconds
    "Begin to connect. address has seven bytes: see bluetoothAddress."!

bluetoothDisconnect: connection
    "End a connection."!

bluetoothSet: number to: bytes
    "Set what others read from a characteristic of this board. The first one has number 0."!

bluetoothNotify: connection at: number with: bytes
    "Send a new value of a characteristic of this board to somebody. Answer false if there is no room yet."!

bluetoothAsk: anArray
    "Ask the other end of a connection. anArray has what, the connection, a handle, the last handle, and bytes. What is
    0 for its services, 1 for characteristics, 2 for descriptors, 3 for a value, 4 to write one, and 5 to write
    without an answer. The answer comes with bluetoothNext."!

bluetoothRoom: connection
    "Answer how many bytes fit into one packet for a connection, or 0 if there is none."!

spi: connection send: bytes receive: aBoolean
    "Send bytes to an SPI device. If aBoolean is true, answer those that it sends at the same time. A
    number instead of bytes sends that many zeros, and 0 only sets up the bus. connection is an Array
    with the clock, output and input pins, the frequency and the mode. See SPI."!

spi: connection sendQuad: bytes from: first to: last
    "Send some of the bytes to an SPI device, four bits at a time. connection has an Array of four data pins in
    place of the output pin. See SPI."!

soundOn: anArray
    "Send sound to a chip on I2S from now on. anArray has the clock, frame and data pins, and how many samples
    there are per second. nil switches it off. See Speaker."!

sound: bytes from: index
    "Play the samples in a ByteArray, from that byte on, in the background. Answer how many bytes there was
    room for. Each sample has two, the low one first."!

tone: bytes hertz: hertz rate: samplesPerSecond volume: percent
    "Fill a ByteArray with a tone, which begins and ends softly. Answer it. See Sound."!

canvas: canvas rectangle: anArray color: color
    "Fill a rectangle: x, y, width and height. canvas is an Array with a ByteArray, the width and the height. See
    Canvas."!

canvas: canvas line: anArray color: color
    "Draw a line with round ends: from x, y, to x, y, and how thick."!

canvas: canvas ring: anArray color: color
    "Draw a ring or a part of it: the x and y of its middle, the outer and the inner radius, the first angle and how
    many degrees, clockwise from the top, and 1 for round ends or 0."!

canvas: canvas triangle: anArray color: color
    "Fill a triangle with these three corners: x, y, x, y, x, y."!

canvas: canvas gradient: anArray colors: twoColors
    "Fill a rectangle, x, y, width and height, from the first color at the top to the second at the bottom."!

canvas: canvas at: anArray jpeg: bytes workspace: aByteArray
    "Draw a JPEG picture with its left upper corner at x, y. The workspace is any ByteArray of 4096 bytes."!

canvas: canvas at: anArray color: color text: aString font: aByteArray
    "Draw a text with its left upper corner at x, y."!

widthOf: aString font: aByteArray
    "Answer how many pixels wide a text is."!

canvas: canvas copy: anArray from: anotherCanvas
    "Copy a part of another canvas to x, y. The part is given by its left, top, width and height."!

uartOpen: connection signal: aSemaphore
    "Open a serial port, and answer its number. aSemaphore is signaled whenever something arrives.
    connection is an Array with the pins to send and to receive on, the baud rate, and the direction
    pin or nil. See UART."!

uartClose: port
    "Stop using a serial port and its pins."!

uart: port write: bytes from: start
    "Put bytes, from start on, into the buffer of a serial port, as far as there is room. Answer how
    many it was. This does not wait."!

uart: port read: count
    "Answer a ByteArray with what has arrived at a serial port, but at most count bytes. This does not
    wait."!

uartNext: port
    "Answer the next byte that has arrived at a serial port, or nil if there is none. This does not
    wait."!

uartAvailable: port
    "Answer how many bytes have arrived at a serial port and were not read yet."! !

!Process methodsFor: 'controlling'!
resume
    "Let this process run, if it is new, suspended or halted. One that has stopped at an error cannot
    go on."!

suspend
    "Hold up this process until resume is sent. If it waits for something, it goes on waiting, and
    stays put when that is over."!

terminate
    "End this process. Its ensure: blocks still run. The prompt cannot be terminated."!

priority: anInteger
    "Set how important this process is, from 1 to 100. One with a higher number runs first."! !

!Process methodsFor: 'accessing'!
state
    "Answer what this process does now: #new, #running, #ready, #sleeping, #waiting, #suspended,
    #halted, #terminating, #terminated, #failed, or #idle for the prompt."! !

!ProcessorScheduler methodsFor: 'processes'!
activeProcess
    "Answer the process that is running, which is the one that sends this."!

processes
    "Answer an Array with all processes that have not ended."!

yield
    "Let other processes of the same priority run first, if any are ready."! !

!Semaphore methodsFor: 'waiting'!
wait
    "Hold up the process that sends this until another process sends signal. If there was a signal for
    which nobody has waited yet, go on at once."!

signal
    "Let the process that has waited longest go on. If none waits, the next wait goes on at once."! !

!Exception methodsFor: 'private'!
findHandler
    "Answer what signal needs to know about the nearest on:do: that handles this exception, or nil if
    there is none. Only signal can send this."!

leaveTo: frame id: id with: anObject
    "Leave everything up to an earlier method, which answers anObject. The ensure: blocks on the way
    run first."!

retryAt: frame id: id with: aBlock
    "Leave everything up to an on:do:, and evaluate it again: with aBlock, or with its own block if
    aBlock is nil."!

failWith: aString
    "Stop this process with an error that nobody can handle any more."! !
