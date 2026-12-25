# Asset fetch

Stability: experimental

`Asset_fetch` (`src/editor/assets/asset_fetch.{hpp,cpp}`, with
`asset_download.{hpp,cpp}` for HTTP and `asset_archive.{hpp,cpp}` for zip) downloads assets
that are too large for the repository - zip archives it extracts, or loose
files of a directory tree - into `res/editor/assets/`. The Operations window's
Scenes group has one button per source:

| Button | Archives | Result |
|---|---|---|
| Fetch Bistro Scene | Google Drive zip of `bistro_lights_compressed/` (the one `scripts/bistro_frame_bench.py` downloads) | `bistro_lights_compressed/bistro_lights_c.gltf` and every other entry |
| Fetch Intel Sponza Scene | Intel Sample Library "Sponza Base Scene" (`https://cdrdv2.intel.com/v1/dl/getContent/830833`) and "Colorful Curtains" (`.../getContent/726650`) | `sponza/base/` and `sponza/curtains/` (glTF + dependencies + `credits_license.txt`), and the host file `sponza/sponza.gltf` |
| Fetch Khronos Sponza Scene | Loose files of `Models/Sponza/glTF/` in the Khronos glTF Sample Assets, from `raw.githubusercontent.com` at a pinned commit | `khronos_sponza/Sponza.gltf`, `Sponza.bin`, its 69 images, `LICENSE.md` and `LicenseRef-CRYENGINE-Agreement.txt` (73 files, 52.7 MB) |

The Intel scenes are CC BY 4.0; `credits_license.txt` carries the required
attribution. The cdrdv2 links redirect to signed CloudFront URLs that expire,
so the source names the cdrdv2 link, never the redirect target.

The Khronos Sponza model files are under the Cryengine Limited License
Agreement (the fetched `LicenseRef-CRYENGINE-Agreement.txt` points to its
terms), its metadata under CC BY 4.0 (`LICENSE.md`). The source is pinned to
the last glTF-Sample-Assets commit that changed `Models/Sponza`
(`4995a638c96d...`), so the file set does not change under the fetch. The
model is one mesh under a node with a 0.008 scale (centimeters to meters),
Y-up, without lights or cameras; it needs no host file.

Each source's license (`Asset_fetch_source::license`) is shown below its
button. The Bistro download states none, and the line says so.

Every fetch is started by the user (or MCP); erhe never commits or
redistributes the fetched files.

## Source

An `Asset_fetch_source` names the extraction root (working-directory
relative, `res/editor/assets`, so below the user root: `doc/editor/config.md` "Files"), a marker file relative to that root, the
archives, and optionally a host file. Each `Asset_fetch_archive` has:

- a packaging: `zip`, or `loose_files` (a directory tree served file by
  file; it takes the `gltf_dependencies` selection only, since there is no
  listing to take every entry from);
- a direct `url` (redirects followed) or a Google Drive file id; for
  `loose_files` the `url` is the tree root;
- an `entry_prefix`: the archive directory taken as the archive's root (only
  entries below it are considered, with the prefix stripped);
- a `gltf_path` the archive must contain;
- a selection: `all_entries`, or `gltf_dependencies` - the glTF, every
  relative buffer and image URI it names (read with
  `erhe::gltf::gltf_uri_to_file_path()`, doc/erhe/gltf.md "File uris", and
  resolved against the glTF's directory), and `extra_paths`. A dependency
  the archive lacks fails the fetch. The Sponza base archive unpacks to
  6.7 GB in 156 entries; its glTF needs 74 of them (2.2 GB) - the 3ds Max /
  FBX / USD variants, unreferenced texture maps and the HDR environment map
  are not extracted;
- `root_extra_paths` (`loose_files`): files relative to the tree root, outside
  `entry_prefix`, written as `destination/<filename>` (the Khronos license
  files);
- a `destination` directory relative to the root;
- `max_received_bytes`, and for a zip `max_extracted_bytes`: what the download
  and the selected entries may have at most ("Limits");
- an optional `sha256` of the zip; a zip with another hash fails the fetch. No
  source states one yet.

## Limits

- A download ends when it has more than the bytes its archive states (a
  `loose_files` part counts all its files together), by its stated size before
  the first byte or by the bytes received. Extraction adds up the stated sizes
  of the selected entries first, and takes no entry beyond them. The bytes also
  have to fit on the disk. A glTF read for its dependencies has at most 64 MiB,
  an archive at most 4096 entries or files.
- A server that sends less than 64 KiB in 60 s fails the download; a connection
  attempt has 10 s. Each request of a redirect has the whole time, and an
  answer that is complete when its time ends is taken.
- Cancel Fetch and the exit of the editor shut the socket down, so they do not
  wait for the server, also during the connection and the TLS handshake. A host
  name lookup of the system cannot be interrupted.
- Redirects are followed one by one, at most 10, and never from https to http.
  The form of the Google Drive page has to name an https URL of a Google host.

## Host file

A source with a `host_path` gets a generated glTF 2.1 file
(`asset.version` and `minVersion` 2.1) that holds no content of its own: a
`files` entry per instanced glTF (URI relative to the host file),
an `externalAssets` entry per file, and one node per instance referencing it
with `externalAsset`, all roots of one scene. Opening it instantiates the
fetched glTFs as prefabs (`doc/plans/gltf_prefabs.md`). Sponza's base scene
and curtains are authored in one Y-up space, so the instance nodes carry no
transform. The host file is the Sponza marker: it is written last.

## Flow

1. The button queues `Asset_fetch::fetch()` out of the ImGui iteration
   (`doc/editor/coding_rules.md` "ImGui-time work").
2. `fetch()` checks the marker file. When it exists nothing is downloaded and
   the status line reads "already present".
3. Otherwise a worker thread (not a Taskflow worker: it blocks on the network
   for minutes) handles the archives in order. A zip archive downloads into
   `res/editor/assets/.fetch_<name>/archive.zip`, its selected entries are
   extracted into the staging `extracted/` directory, and the zip is deleted.
   Google Drive answers a large file with a virus-scan warning page; its form
   action plus hidden fields (`confirm`, `uuid`, ...) is the download URL. A
   `loose_files` part downloads straight into `extracted/<destination>/`
   over one keep-alive connection: the glTF first, then every buffer and
   image it names, `extra_paths` and `root_extra_paths`. A status other than
   200 (a missing file answers 404) fails the fetch.
4. Extraction refuses absolute entry paths and paths that leave the root;
   miniz checks each entry's CRC32. A `loose_files` part applies the same
   check to every path its downloaded glTF names, before requesting it.
5. After every archive (and the host file), the staging directory's top-level
   entries are moved into the root. A destination that already exists
   (without the marker) fails the fetch rather than merging into it. The
   staging directory is removed in every outcome, so a failed or cancelled
   fetch leaves nothing that the marker check could mistake for a fetch.
6. The worker hands completion to the main thread through the scene commit
   queue; on success the asset browser rescans.

While a fetch runs its button is replaced by a progress bar (download bytes,
then extracted bytes, per archive: "downloading 1/2"; per file for a
`loose_files` part: "downloading 12/73") and a **Cancel Fetch** button; the
other sources' buttons are disabled. Editor shutdown cancels and
joins a running fetch before the commit queue is cleared.

## MCP

- `asset_fetch {source: bistro | intel_sponza | khronos_sponza}` starts the
  fetch the button starts and returns the status at once ("already present"
  when the marker exists). Refused while a fetch runs.
- `get_asset_fetch_status` returns `Asset_fetch_status`: state, running,
  source, archive and file index / count, current bytes, message (the marker
  path when completed, the error when failed).
- `cancel_asset_fetch` is the Cancel Fetch button.

## Dependencies

- HTTPS: cpp-httplib's client with OpenSSL as its TLS backend on every
  platform (`doc/cmake_conventions.md` "vcpkg"). Root certificates come from
  the OS: httplib reads the Windows certificate store and the macOS keychain;
  the Linux CA bundle and the Android conscrypt APEX directory (or
  `/system/etc/security/cacerts`) are passed explicitly, since OpenSSL would
  look in the directory compiled into it.
- Zip: miniz, fetched by CPM, built with `MINIZ_NO_ZLIB_COMPATIBLE_NAMES`
  (only the `mz_` API is used; the zlib-named aliases collide with zlib
  headers httplib includes on Linux).
- glTF dependency scan and host file: nlohmann/json.
