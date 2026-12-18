# Open items: Network library and the OpenSSL dependency

Status: in progress

One topic of `doc/plans/open_items.md`, which states the rules of the list.

Read first: `doc/erhe/net.md`; for the dependency `doc/cmake_conventions.md`
"vcpkg".

## An agent can close

- The `hextiles` executable links `erhe::net` and uses nothing of it: drop the link.

## Needs another platform or hardware

- Build `editor` and `erhe_net_tests` on Windows and macOS, and run the tests,
  before a push to `main`: the socket, `poll()` / `WSAPoll()` and TLS code, the
  vcpkg install (`cmake/vcpkg.cmake`, `cmake/triplets/`) and the switch of
  httplib to OpenSSL have been compiled on Linux and Android only.
- Run an asset fetch on Quest: it checks the certificate directory of Android
  with OpenSSL (`doc/editor/asset_fetch.md` "Dependencies"). The APK builds.

## Needs the user

- Look at the Network window: create a certificate, start the server with it,
  connect with the same file as the trusted certificate, disconnect.

## On hold

- The entries of `doc/erhe/net.md` "Limits" (name lookup that blocks, client
  authentication, `epoll` / `kqueue`), until a feature needs them.
