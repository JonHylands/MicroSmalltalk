# WiFi, the internet and Bluetooth

These work on the ESP32-S3. On Linux sockets are real as well, and the rest is pretended, for tests. The classes are
in `net/`, and only devices that ask for them have them, in their [device.txt](../README.md#devices-and-projects):

    path = ../..                    # where net/ is
    uses = net net/http net/bluetooth

What goes wrong is a `DeviceError`. Whatever waits only holds up its own process.

## WiFi

    wifi := WiFi new.
    wifi join: 'home' password: (Settings at: #wifiPassword).
    wifi address.
    wifi networks do: [:each | Transcript show: each printString; cr].

`join:password:` waits up to 20 seconds. After that the board joins again by itself whenever the connection is lost; `startToJoin:password:`
does not wait, and `whenChanged:` evaluates a block at each change. `host: 'robot' password: 'secret99'` makes the board a network of its own,
at 192.168.4.1, also while it has joined another. Passwords are not kept by the firmware.

## Sockets

    socket := Socket connectTo: 'example.com' port: 80.
    [socket write: 'hello'. socket nextLine] ensure: [socket close].

This waits up to 15 seconds for the other end; `connectTo:port:timeout:` takes another time. `connectSecurelyTo:port:` is the same with encryption (TLS), `ServerSocket port: 5000` waits for others, and `UdpSocket` sends single
packets. Up to 16 can be open. A certificate has to be for the right host and from a known authority, but its dates are not checked,
because the board may not know what day it is. The board cannot be a server with encryption.

## The web

    (HttpClient get: 'https://example.com/') body.
    (HttpClient post: 'http://192.168.1.20/lamp' json: aDictionary) json.

    server := HttpServer port: 80.
    server on: 'GET' path: '/' do: [:request | '<h1>Hello</h1>'].
    server on: 'GET' path: '/battery' do: [:request | battery millivolts].
    server start.

What a block answers becomes a page, a text or JSON. Everybody in the network can use the server.

## The time

    clock := NetworkClock new.
    clock synchronize; asString.                    "UTC; or set offset: to the minutes ahead of it"

## ESP-NOW

Short messages from one ESP32 to another, without a network. All need to be on the same channel.

    wifi := WiFi new. wifi beStation; channel: 6.
    radio := EspNow new.
    radio sendToAll: 'hello'.
    message := radio receive.                       "asString, bytes, sender, strength"

    radio addBoard: #[16rF4 16r12 16rFA 16r9F 16r16 16rA8].  "what wifi macAddress answers there"
    radio send: 'hello' to: #[16rF4 16r12 16rFA 16r9F 16r16 16rA8].  "true if it has arrived"

## Bluetooth

This is Bluetooth Low Energy. A stream of text, for the many apps that know the UART service of Nordic:

    serial := BluetoothSerial named: 'robot'.
    serial write: 'hello'.
    serial nextLine.

`Bluetooth` can offer any services and use those of others; its class comment has an example. There is no pairing and no
encryption yet, so everybody nearby can connect.

## Tests

`tests/test_net.py` runs with `make test`. `tests/radio_on_board.py` needs only a board, with `build/net_test.img` as its application.

- Tried with other machines: joining a network and being one, both web classes, https, and the clock.
- ESP-NOW and Bluetooth: tried between a TinyS3 and a TinyPICO with a test program in C. ESP-NOW both ways, to one board and to
  all, and encrypted; 1000 messages of 250 bytes each way arrived without a loss. Bluetooth offering and using services: reading,
  writing, notifying, and `BluetoothSerial`. The same between
  a TinyS3 and a XIAO ESP32-S3 that both run MicroSmalltalk. Bluetooth has not been tried with a phone.
- The radio sends with 19 dBm at most. At 20, the usual setting, the XIAO garbled most of what it sent. Messages to one board are
  repeated and arrived all the same, but those to all boards were lost. Later the same XIAO garbled nearly everything at 19 as well,
  and nothing at 11. For such a board, set `CONFIG_ESP_PHY_MAX_WIFI_TX_POWER=11` in its `sdkconfig` and build again.
