# erhe::net

Stability: experimental

TCP messages between a server and its clients, over IPv4 or IPv6 and optionally
encrypted with TLS, using BSD sockets and `poll()` on Windows, Linux, macOS and
Android. The editor's Network window
(`src/editor/experiments/network_window.cpp`) and the `net-test` executable
use it. The editor's MCP server is HTTP and uses `cpp-httplib` instead.

## Interface

- `Client` (`client.hpp`): one connection to a server.
- `Server` (`server.hpp`): listens, and sends to one client (`send()`) or to
  all of them (`broadcast()`). A `Connection_id` names a client and is never
  used again.
- `connection.hpp`: `Connection_state`, `Connection_id`, `Send_result`,
  `Disconnect_reason`, and `to_bytes()` / `to_string_view()` for text.
- `local_address.hpp`: `get_local_addresses()`.
- `shared_key.hpp`: `Shared_key`, a secret that both ends have.
- `tls.hpp`: `Tls_certificate`, `Tls_client_config` and
  `make_self_signed_certificate()`.

These headers include no platform or OpenSSL header. `Socket`,
`Tls_connection`, `Poll_sockets`, `Ring_buffer` and `net_os.hpp` are the
implementation.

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

## Addresses

- `connect()` tries the addresses of a name one after the other, in the order
  of the system, until one connects. Each gets the connect timeout (10
  seconds, `set_connect_timeout()`).
- `listen("::")` takes IPv6 and IPv4 clients, `listen("0.0.0.0")` IPv4 clients
  only. A name with several addresses listens at the first usable one only.
- The address of an IPv4 client is reported as IPv4 (`127.0.0.1`), also by a
  server that listens at `::`.
- `get_local_addresses()` lists what another computer can give to `connect()`:
  the addresses of the interfaces that are up, without loopback and
  link-local ones, IPv4 first. It asks the system at each call, so call it when
  the list is needed and not per frame. A firewall or a router can still be in
  the way, and the addresses of virtual networks are in the list too.

## Encryption

`listen()` with a `Tls_certificate` and `connect()` with a `Tls_client_config`
make a TLS 1.3 connection (OpenSSL), and so do both with a `Shared_key`
("Shared key"). Without them the connection is plain text. Neither end falls
back from one of the three to another: ends that differ do not connect.

- The client connects only to a server whose certificate chains to
  `trusted_certificates` and names `server_name`, or the address given to
  `connect()`. There is no way to skip the check, and the certificates of the
  system are not used.
- `make_self_signed_certificate()` makes a certificate for servers without a
  certificate authority. Its `certificate` part is what clients get as
  `trusted_certificates`; `private_key` stays with the server.
- The server does not ask clients for a certificate: anyone who reaches the
  port can connect, encrypted.
- The connected event comes after the handshake, which has the connect timeout
  too. A failed handshake is `connect_failed` for the client and no event for
  the server; the log says why.
- A connection that ends without the closing message of TLS was cut on the way
  or dropped by its peer: `connection_lost` instead of `peer_closed`.

- A server keeps at most 32 connections that have not finished the handshake
  (`Server::max_handshake_count`). One more drops the oldest of them, so
  strangers who only hold connections open do not keep others out, and
  connected clients are not touched.

### Shared key

With a `Shared_key` at both ends there are no certificates, and only who has
the key can connect. Each end proves to the other that it has the key without
sending it.

- The key is a TLS 1.3 external pre-shared key with an ephemeral key exchange
  (`psk_dhe_ke`) and `TLS_AES_128_GCM_SHA256`: who learns the key later can
  not read what was recorded before. There are no tickets and no early data.
- A client with a key accepts no certificate at all, also a valid one, and both
  ends check after the handshake that it used the key.
- `Shared_key::make_random()` makes the 128 bits. Never make a key from
  something that a person chose: who records a handshake can try short
  passwords at leisure.
- The class has no text form and clears its memory. Give out
  `get_secret_bytes()` only to what hands the key to the other end or stores it.
- A wrong key is `connect_failed`, like a host that is not there. A client in
  plain text gets a connected event, since its TCP connection is made, and is
  disconnected as soon as it sends something or after the connect timeout.

The Network window is encrypted when its certificate files are set
(`Network_config`), and creates a self-signed pair. `net-test` takes
`--certificate`, `--private-key` and `--trusted-certificates`.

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

- The name lookup blocks the caller.
- Only a shared key authenticates clients. Without one listen on `127.0.0.1`
  unless everyone on the network may connect.
- Each poll passes every socket to the kernel, which is fine for tens of
  connections. Hundreds of mostly idle ones call for `epoll` / `kqueue`
  behind `Poll_sockets`.
- Before Windows 10 version 2004 `WSAPoll()` does not report a failed connect,
  so the client waits for the connect timeout there.

## Tests

`erhe_net_tests` (`src/erhe/net/test/`) covers the socket options, the ring
buffer, the local addresses, the TLS layer in memory, and loopback connections over IPv4 and IPv6,
plain, encrypted and with a shared key: stalled readers, peers that leave or send bad input,
handlers that disconnect, the events, the certificates, keys and peers TLS
refuses, and the limit of unfinished handshakes.
