# erhe::net

Stability: experimental

TCP messages between a server and its clients, over BSD sockets and `poll()`
on Windows, Linux, macOS and Android. The editor's Network window
(`src/editor/experiments/network_window.cpp`) and the `net-test` executable
use it. The editor's MCP server is HTTP and uses `cpp-httplib` instead.

## Interface

- `Client` (`client.hpp`): one connection to a server.
- `Server` (`server.hpp`): listens, and sends to one client (`send()`) or to
  all of them (`broadcast()`). A `Connection_id` names a client and is never
  used again.
- `connection.hpp`: `Connection_state`, `Connection_id`, `Send_result`,
  `Disconnect_reason`, and `to_bytes()` / `to_string_view()` for text.

These headers include no platform header. `Socket`, `Poll_sockets`,
`Ring_buffer` and `net_os.hpp` are the implementation.

Call `initialize_logging()` (`net_log.hpp`) and `initialize_net()`
(`connection.hpp`, starts Winsock) once before use.

## Connection rules

- Everything runs on the calling thread, and handlers run inside `poll()`
  only. Call `poll()` regularly, in the closed state too: it delivers the
  last disconnected event. `poll(0)` suits a frame loop.
- Each client of a server gets one connected and one disconnected event. Each
  `Client::connect()` that returns true gets at most one connected event and
  then one disconnected event, whose `Disconnect_reason` is `connect_failed`
  when the connection was never made.
- A handler may send, disconnect, connect or listen. It must not call `poll()`,
  replace the handler that is running, or destroy the `Client` or `Server`.
- A message passed to a receive handler is valid until the handler returns.
- `send()` returns `queued` when the message is in the send queue. After
  `queue_full` the connection is intact: try again after a poll.
- `disconnect()` sends the queued messages first: the state is `closing`
  while further polls send them. A second `disconnect()`, a new `connect()`
  or `listen()`, or destroying the object closes at once and drops them.
- A packet with a wrong magic or a length over the limit closes the
  connection it came from (`protocol_error`).

## Protocol and queues

A packet is an 8-byte header, the magic `0x45726865` and the message length as
32-bit integers in the byte order of the host, followed by the message. An
empty message is a message.

The send and the receive queue of a connection start at 64 KiB and grow up to
4 MiB, which also limits a packet. One poll reads at most 4 MiB from a
connection, so that a fast sender does not hold the caller.

## Socket setup

Every created or accepted socket goes through `prepare_socket()`
(`net_os.hpp`): it turns off the send delay (`TCP_NODELAY`) and makes the
socket non-blocking (an accepted socket does not inherit this on Linux).
Writing to a closed connection is an error result and never `SIGPIPE`:
`send()` passes `ERHE_NET_SEND_FLAGS`, and macOS sets `SO_NOSIGPIPE` instead.
`Socket_option::ReceiveTimeout` and `SendTimeout` are in milliseconds on every
platform.

## Limits

- IPv4 only, and `connect()` tries the first address of a name only. The name
  lookup blocks the caller.
- No connect timeout other than the system's.
- No encryption and no authentication: listen on `127.0.0.1` unless the
  network is trusted.
- Each poll passes every socket to the kernel, which is fine for tens of
  connections. Hundreds of mostly idle ones call for `epoll` / `kqueue`
  behind `Poll_sockets`.
- Before Windows 10 version 2004 `WSAPoll()` does not report a failed connect,
  so the client stays in `connecting` there.

## Tests

`erhe_net_tests` (`src/erhe/net/test/`) covers the socket options, the ring
buffer, and loopback connections: stalled readers, peers that leave or send
bad input, handlers that disconnect, and the events.
