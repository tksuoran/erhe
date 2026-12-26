# Open items: Network library and the OpenSSL dependency

Status: in progress

One topic of `doc/plans/open_items.md`, which states the rules of the list.

Read first: `doc/erhe/net.md`; for the dependency `doc/cmake_conventions.md`
"vcpkg".

## Needs another platform or hardware

- Build `editor` and `erhe_net_tests` on Windows and macOS, and run the tests,
  before a push to `main`: the socket, `poll()` / `WSAPoll()` and TLS code, the
  vcpkg install (`cmake/vcpkg.cmake`, `cmake/triplets/`) and the switch of
  httplib to OpenSSL have been compiled on Linux and Android only.
- Run an asset fetch on Quest: it checks the certificate directory of Android
  with OpenSSL (`doc/editor/asset_fetch.md` "Dependencies"). The APK builds.

- `Rejoin.only_so_many_results_wait` (`hextiles_net_tests`) failed once on the hosted Windows runner (nightly of
  2026-12-26, 13bd28e54), after good runs. Unproven: `fill_the_queue_of_raw()` sends a fixed 8.5 MiB, and a system that
  buffers more leaves room in the queue. Repeat it on Windows with the queue's fill level logged; fill until it is full.

## Needs the user

- Look at the Network window: create a certificate, start the server with it,
  connect with the same file as the trusted certificate, disconnect.

## On hold

- The entries of `doc/erhe/net.md` "Limits" (name lookup that blocks, client
  authentication, `epoll` / `kqueue`), until a feature needs them.
