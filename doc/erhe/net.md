# erhe::net Review

Stability: experimental

## What it is

A cross-platform (Windows/Linux/macOS) TCP networking layer built on raw BSD sockets with `poll()`.

- **`Socket`** - non-blocking TCP socket with ring-buffered send/receive and a custom packet framing protocol (8-byte header: 4-byte magic `"Erhe"` + 4-byte length)
- **`Server`** - accepts multiple clients, broadcasts, polls via `poll()`
- **`Client`** - connects to a server, sends/receives
- **`Ring_buffer`** - ring buffer that grows up to a limit, for buffering I/O; single-threaded
- **`Poll_sockets`** - the `pollfd` array of one `poll()` call (`WSAPoll()` on Windows), kept by `Client` and `Server` between polls
- Platform-specific error handling for Windows (Winsock) and Unix (errno)

## Strengths

- **Well-structured**: Clean separation between socket, client, server, platform layer
- **Non-blocking I/O**: All sockets are non-blocking with `poll()`-based polling - fits well into a game loop via `poll(0)`
- **Packet framing**: Built-in message framing with magic + length header - no partial-message headaches
- **Cross-platform**: Proper Windows/Unix abstraction with a shared API surface
- **Bounded queues**: the send and receive queue of a connection start at 64 KiB and grow up to 4 MiB, which also limits a message (header included)
- **Already integrated**: `Network_window` in the editor provides a working test harness

## Socket setup

Every created or accepted socket goes through `prepare_socket()` (`net_os.hpp`): it turns off the send delay (`TCP_NODELAY`) and makes the socket non-blocking (an accepted socket does not inherit this on Linux). Writing to a closed connection is an error result and never `SIGPIPE`: `send()` passes `ERHE_NET_SEND_FLAGS`, and macOS sets `SO_NOSIGPIPE` instead. `Socket_option::ReceiveTimeout` and `SendTimeout` are in milliseconds on every platform.

`erhe_net_tests` covers the options, the ring buffer and a loopback connection with a stalled reader and with a disconnected peer.

## Connection rules

- A packet with a wrong magic or a length over the limit closes the connection it came from, with a warning in the log. An empty message is a message.
- `send()` returns false when there is no connection, when the message is over the limit, when the queue has no room for it, or when the connection is lost.
- `disconnect()` sends the queued messages first: the state is `CLOSING` while further polls send them. A second `disconnect()`, a new `connect()` or `listen()`, or destroying the object closes at once and drops them.
- A receive handler may send, disconnect and reconnect. It must not call `poll()` or destroy the `Client` or `Server` that called it.

## Issues & Gaps

1. **No threading** - everything is poll-based on the caller's thread. For an MCP server you'd need to either poll from the main loop (which is already done in `Network_window::update_network()`) or run a dedicated thread. Polling at 0ms timeout is fine for the editor's frame loop.

2. **No TLS/SSL** - plain TCP only. MCP typically runs over `stdio` or `SSE/HTTP`, not raw TCP. Using this for an MCP-like protocol means building a custom transport.

3. **No HTTP support** - MCP's standard transports are stdio and HTTP+SSE (streamable HTTP). This library is raw TCP with a custom binary framing protocol. Options:
   - Build HTTP parsing on top (significant effort)
   - Define a custom MCP transport over raw TCP (non-standard but workable)
   - Use this as the substrate and add an HTTP layer (e.g., integrate a lightweight HTTP library)

4. **IPv4 only** - hardcoded to `AF_INET` / `sockaddr_in`. No IPv6 support.

5. **`poll()` scalability** - each poll passes every socket to the kernel, so its cost grows with the number of connections. Fine for a few editor clients; hundreds of mostly idle connections call for `epoll` / `kqueue` behind `Poll_sockets`. Before Windows 10 version 2004 `WSAPoll()` does not report a failed connect, so the client stays in `CLIENT_CONNECTING` there.

6. **No per-client send** on `Server` - only `broadcast()`. For MCP you'd need to send responses to specific clients.

7. **No message routing/dispatch** - the receive handler gives raw bytes. JSON-RPC parsing/dispatch would need to be built on top for MCP.

## Verdict for MCP Server

Usable as a starting point, but not a direct fit. The core TCP plumbing (non-blocking sockets, ring buffers, packet framing, poll-based I/O) is solid and well-written. However, MCP expects either stdio or HTTP transports with JSON-RPC 2.0 message framing.

### Practical options

- **Option A: Custom TCP transport for MCP** - Use `erhe::net` as-is with the existing binary framing, implement JSON-RPC message serialization on top. Works for a custom editor-to-Claude-Code bridge but wouldn't be a standard MCP server that other MCP clients can connect to.

- **Option B: Stdio-based MCP** - Bypass `erhe::net` entirely. MCP over stdio is simplest: the editor spawns a child process and communicates via stdin/stdout with newline-delimited JSON-RPC. No networking needed.

- **Option C: HTTP transport** - Add a lightweight HTTP server (e.g., cpp-httplib, Boost.Beast) for proper MCP SSE/streamable HTTP support. `erhe::net` isn't the right layer for this.

The library is a good low-level networking foundation. For "expose editor commands via MCP protocol," Option B (stdio) is the simplest path, Option C (HTTP library) is the most standards-compliant. Using `erhe::net` directly works for a proprietary TCP protocol between editor instances.
