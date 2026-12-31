"Bluetooth Low Energy. The board can offer values to phones and other boards, and use those of others:

    bluetooth := Bluetooth named: 'robot'.
    battery := BluetoothService id: 16r180F.
    level := battery add: 16r2A19 for: #(read notify).
    level value: #[90].
    bluetooth
        addService: battery;
        start;
        advertise.

    (bluetooth devicesWithin: 3 seconds) do: [:each | Transcript show: each printString; cr].
    connection := bluetooth connectTo: device.

See BluetoothSerial for a simple stream of text. Nothing is encrypted, and anybody nearby can connect. Up
to three connections are possible. One Bluetooth is enough.

Blocks such as those of whenWritten: are evaluated one after the other by a process, and can use all of
this. An error in one is shown in the Transcript.

Instance variables:
    name               A String.
    services           An Array with the BluetoothServices of this board.
    happened           A Semaphore that is signaled when something has happened.
    process            The Process that takes it, or nil if Bluetooth is off.
    isReady            Whether the hardware has started.
    connections        A Dictionary with the BluetoothConnections, by their numbers.
    advertisement      What the board tells others, for Smalltalk bluetoothAdvertise:, or nil if nothing.
    devices            A Dictionary with the BluetoothDevices that were found, by their addresses.
    isScanning         Whether it is looking for devices.
    attempt            #waiting while it is connecting, then the BluetoothConnection, or nil if that failed.
    connectBlock       What to evaluate when somebody has connected, or nil.
    disconnectBlock    The same for the end of a connection.
    work               An Array with the blocks to evaluate.
    hasWork            A Semaphore with a signal for each.
    worker             The Process that evaluates them.
    lostCount          How many things that happened were lost because there were too many."!

Object subclass: #Bluetooth
    instanceVariableNames: 'name services happened process isReady connections advertisement devices isScanning attempt connectBlock disconnectBlock work hasWork worker lostCount'!

!Bluetooth class methodsFor: 'instance creation'!
named: aString
    "Answer a Bluetooth that has not started yet."

    ^self new initialize: aString; yourself.! !

!Bluetooth methodsFor: 'initialization'!
initialize: aString

    name := aString.
    services := #().
    happened := Semaphore new.
    isReady := false.
    isScanning := false.
    connections := Dictionary new.
    devices := Dictionary new.
    lostCount := 0.!

addService: aService
    "Offer a BluetoothService. This has to be done before start."

    process isNil ifFalse: [^self error: 'Bluetooth is running already'].
    services := services , {aService}.! !

!Bluetooth methodsFor: 'running'!
start
    "Switch Bluetooth on, and wait until it is ready."

    | begin number |
    process isNil ifFalse: [^self].
    isReady := false.
    connections := Dictionary new.
    Smalltalk
        bluetoothStart: name
        services: (services collect: [:each | each description])
        signal: happened.
    number := 0.
    services do: [:service |
        service characteristics do: [:each |
            each startIn: self number: number.
            number := number + 1]].
    self startProcesses.
    begin := Smalltalk milliseconds.
    [isReady] whileFalse: [
        (Smalltalk millisecondsSince: begin) > 5000 ifTrue: [
            self stop.
            ^DeviceError signal: 'Bluetooth does not start'].
        Smalltalk wait: 5].!

stop
    "Switch Bluetooth off. This ends all connections."

    | old |
    process isNil ifTrue: [^self].
    old := process.
    process := nil.
    isReady := false.
    isScanning := false.
    advertisement := nil.
    Smalltalk bluetoothStop.
    connections do: [:each | each take: #(disconnected 0 0 0 #[] 0)].
    connections := Dictionary new.
    services do: [:service | service characteristics do: [:each | each stopped]].
    old terminate.
    worker == Processor activeProcess ifFalse: [worker terminate].! !

!Bluetooth methodsFor: 'being found'!
advertise
    "Let others find this board and connect to it, until stopAdvertising. They see its name and the ids of its
    services, as far as there is room."

    self advertise: self idFields connectable: true every: 100.!

advertiseData: bytes
    "Only send bytes to everybody again and again, such as the value of a sensor. The first two are the number of a
    maker, or 255 and 255. There can be 26."

    self advertise: (self field: 255 with: bytes) connectable: false every: 100.!

advertise: fields connectable: aBoolean every: milliseconds
    "Send fields: a ByteArray with a length, a number of the standard, and bytes, for each. Whoever asks for more
    gets the name."

    advertisement := {#[2 1 6] , fields. self field: 9 with: name. aBoolean. milliseconds}.
    Smalltalk bluetoothAdvertise: advertisement.!

stopAdvertising

    advertisement := nil.
    Smalltalk bluetoothAdvertise: nil.! !

!Bluetooth methodsFor: 'finding others'!
devicesWithin: milliseconds
    "Listen for that long, and answer an Array with a BluetoothDevice for each that was heard."

    self startScan: milliseconds.
    [isScanning] whileTrue: [Smalltalk wait: 10].
    ^devices values.!

deviceWith: aBlock within: milliseconds
    "Answer the first BluetoothDevice for which aBlock answers true, or nil if there is none in that time:
    bluetooth deviceWith: [:each | each name = 'robot'] within: 5 seconds."

    self startScan: milliseconds.
    ^[[isScanning] whileTrue: [
        devices do: [:each | (aBlock value: each) ifTrue: [^each]].
        Smalltalk wait: 10].
    devices do: [:each | (aBlock value: each) ifTrue: [^each]].
    nil] ensure: [isScanning ifTrue: [Smalltalk bluetoothScan: 0 active: true]].!

connectTo: aDevice
    "Connect to a BluetoothDevice, and answer the BluetoothConnection. It is a DeviceError if that takes longer
    than 10 seconds."

    | begin |
    attempt == #waiting ifTrue: [^DeviceError signal: 'Bluetooth is connecting already'].
    attempt := #waiting.
    [Smalltalk bluetoothConnectTo: aDevice address within: 10 seconds] ifCurtailed: [attempt := nil].
    begin := Smalltalk milliseconds.
    [attempt == #waiting] whileTrue: [
        (Smalltalk millisecondsSince: begin) > 12000 ifTrue: [attempt := nil].
        Smalltalk wait: 5].
    ^attempt ifNil: [DeviceError signal: 'the device does not answer'].! !

!Bluetooth methodsFor: 'accessing'!
name

    ^name.!

address
    "Answer a ByteArray with the six bytes of the address of this board and one for its kind."

    ^Smalltalk bluetoothAddress.!

connections
    "Answer an Array with all BluetoothConnections."

    ^connections values.!

lostCount

    ^lostCount.!

whenConnected: aBlock
    "Evaluate aBlock when another device has connected to this one. It can take the BluetoothConnection."

    connectBlock := aBlock.!

whenDisconnected: aBlock
    "Evaluate aBlock when a connection has ended. It can take the BluetoothConnection."

    disconnectBlock := aBlock.! !

!Bluetooth methodsFor: 'private'!
later: aBlock
    "Have the worker evaluate aBlock. The process that takes what happens must not wait for anything else."

    work := work , {aBlock}.
    hasWork signal.!

startProcesses

    work := #().
    hasWork := Semaphore new.
    worker := [self doWork] newProcess.
    worker
        name: 'bluetooth work';
        resume.
    process := [self takeEvents] newProcess.
    process
        name: 'bluetooth';
        priority: Processor userInterruptPriority;
        resume.!

doWork

    | block |
    [true] whileTrue: [
        hasWork wait.
        block := work first.
        work := work copyFrom: 2 to: work size.
        block on: Error do: [:problem | Transcript show: 'bluetooth: ' , problem description; cr]].!

takeEvents

    | event |
    [true] whileTrue: [
        [(event := Smalltalk bluetoothNext) isNil] whileTrue: [happened wait].
        lostCount := lostCount + (event at: 6).
        self take: event].!

take: event
    "Take what has happened: see bluetoothNext."

    | what connection |
    what := event at: 1.
    what == #found ifTrue: [^self takeDevice: event].
    what == #ready ifTrue: [^isReady := true].
    what == #scanned ifTrue: [^isScanning := false].
    what == #connected ifTrue: [^self takeConnection: event].
    what == #notConnected ifTrue: [
        attempt == #waiting ifTrue: [attempt := nil].
        ^self advertiseAgain].
    connection := connections at: (event at: 2) ifAbsent: [^self].
    what == #written ifTrue: [^(self characteristicAt: (event at: 3)) writtenBy: connection with: (event at: 5)].
    what == #subscribed ifTrue: [
        ^(self characteristicAt: (event at: 3)) subscribe: connection to: (event at: 4) = 1].
    what == #disconnected ifTrue: [self forget: connection at: (event at: 2)].
    connection take: event.!

takeDevice: event

    | bytes address device |
    bytes := event at: 5.
    address := bytes copyFrom: 1 to: 7.
    device := devices at: address ifAbsent: [nil].
    device isNil ifTrue: [
        "Somewhere there may be more of them than there is memory for."
        devices size >= 100 ifTrue: [^self].
        device := BluetoothDevice address: address.
        device notConnectable.
        devices at: address put: device].
    device
        heardAt: (event at: 4)
        connectable: (event at: 3) = 1
        saying: (bytes copyFrom: 8 to: bytes size).!

takeConnection: event

    | connection |
    connection := BluetoothConnection new.
    connection initialize: event of: self.
    connections at: (event at: 2) put: connection.
    connection isOurs ifTrue: [^attempt := connection].
    connectBlock isNil ifFalse: [self later: [connectBlock cull: connection]].
    self advertiseAgain.!

forget: connection at: number

    connections removeKey: number.
    services do: [:service |
        service characteristics do: [:each | each subscribe: connection to: false]].
    disconnectBlock isNil ifFalse: [self later: [disconnectBlock cull: connection]].
    self advertiseAgain.!

advertiseAgain
    "The hardware stops advertising when somebody connects. Go on if there is room for more."

    (advertisement isNil or: [connections size >= 3]) ifTrue: [^self].
    [Smalltalk bluetoothAdvertise: advertisement] on: DeviceError do: [:problem | nil].!

startScan: milliseconds

    isScanning ifTrue: [^DeviceError signal: 'Bluetooth is looking for devices already'].
    devices := Dictionary new.
    isScanning := true.
    [Smalltalk bluetoothScan: milliseconds active: true] ifCurtailed: [isScanning := false].!

characteristicAt: number
    "Answer the characteristic that the firmware knows by this number. They are counted from 0."

    | left |
    left := number.
    services do: [:each |
        left < each characteristics size ifTrue: [^each characteristics at: left + 1].
        left := left - each characteristics size].!

idFields
    "Answer the ids of the services for advertise, those that fit into 28 bytes."

    | short long |
    short := #[].
    long := #[].
    services do: [:each |
        each id size = 2
            ifTrue: [short size < 8 ifTrue: [short := short , each id]]
            ifFalse: [long isEmpty ifTrue: [long := each id]]].
    ^(self field: 3 with: short) , (self field: 7 with: long).!

field: number with: bytes
    "Answer the bytes of a field. There is none if bytes is empty."

    | field |
    bytes isEmpty ifTrue: [^#[]].
    field := ByteArray new: bytes size + 2.
    field
        at: 1 put: bytes size + 1;
        at: 2 put: number;
        replaceFrom: 3 to: bytes size + 2 with: bytes startingAt: 1.
    ^field.! !
