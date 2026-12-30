# Android support

Stability: experimental

The editor builds and runs on Android (arm64-v8a, API 21+, NDK r28). The
graphics backend there is **Vulkan only** - the OpenGL backend is desktop-only.
The APK renders the editor's UI, survives backgrounding and resuming, and logs
to logcat. What is still missing for a usable phone build - touch gestures,
the soft keyboard, DPI scaling, the final package id - is in the plan linked
at the end.

Quest builds on the same pipeline through Gradle product flavors (`mobile` and
`quest`); see `doc/quest.md`. The two documents are maintained together: when
the mobile flavor or the shared core changes here, check whether
`doc/quest.md` needs a matching update, and vice versa.

## Updating SDL

SDL is pinned (CPM `GIT_TAG` via `ERHE_SDL_GIT_TAG` in `CMakeLists.txt`) to a
tag of the **tksuoran/SDL fork**. The branch below that tag carries
all of erhe's `android-project/` changes as topic commits on top of upstream
SDL: the erhe `app/build.gradle`, the manifests, `ErheActivity.java`, the
quest flavor manifest, the hwasan wrap script, and the removal of the
template `app/jni/` tree. erhe's `android-project/` directory is a pure
mirror of the branch's `android-project/` at exactly the pinned commit; the
mirror state is recorded in `android-project/SDL_SYNC_COMMIT` and enforced at
configure time (mismatch is a `FATAL_ERROR`).

Rules:

- **Never edit `android-project/` directly in the erhe repo** (the stamp file
  is the one exception). Make the change in the fork, on top of the pinned
  tag, give it a new tag and sync it over; `scripts/update_sdl.py` deletes anything the fork does not have.
- **Never edit `ERHE_SDL_GIT_TAG` by hand**; the script rewrites it together
  with the stamp so the pin and the mirror cannot drift. Drift would let the
  Java shim and the SDL3 C library diverge, which surfaces as an "SDL C/Java
  version mismatch" dialog at app launch.
- The SDL Java shim files (`org/libsdl/app/*.java`) stay byte-identical to
  upstream; erhe's only shim customization is the `ErheActivity` subclass.

To update SDL, make the branch and the tag of the fork by the fork rule of
[cmake_conventions.md](cmake_conventions.md) "Dependencies", based on a tag of
upstream SDL, and push both. Then, with `<sdl>` the worktree of that branch:

```bash
py -3 scripts/update_sdl.py --sdl-repo <sdl> --ref <tag> --tag <tag>
```

To test before the push, add `--no-fetch` and configure with
`-DCPM_sdl_SOURCE=<sdl>`.

The script stops when `android-project/` has changes that the pinned commit of
the fork does not have, since the sync would remove them: add them to the
branch as a commit first, then run it with `--local-changes-in-fork`. It also
refuses a commit that is not reachable from a branch or tag on GitHub.

After the sync: re-run the configure script (the drift guard re-checks the
pin), rebuild the quest APK, and launch on device - the SDL version check
(`SDLActivity` Java constants vs `nativeGetVersion()`) passes only when shim
and C library really came from the same commit.

## Build wiring

### CMake

The top-level `CMakeLists.txt` has an Android branch in its platform
detection block that sets `ERHE_TARGET_OS_ANDROID`, defines `ERHE_OS_ANDROID`
and sets `VOLK_STATIC_DEFINES` to `VK_USE_PLATFORM_ANDROID_KHR`. Immediately
after it, Android force-locks the option set:

```cmake
if (ERHE_TARGET_OS_ANDROID)
    set(ERHE_GRAPHICS_API "vulkan"  CACHE STRING "" FORCE)
    set(ERHE_WINDOW_LIBRARY   "sdl"     CACHE STRING "" FORCE)
    set(ERHE_RAYTRACE_LIBRARY "bvh"     CACHE STRING "" FORCE) # editor; "none" for power_deluxe
    set(ERHE_PROFILE_LIBRARY  "none"    CACHE STRING "" FORCE)
    set(ERHE_MALLOC_LIBRARY   "none"    CACHE STRING "" FORCE)
    set(ERHE_USE_ASAN         OFF       CACHE BOOL   "" FORCE)
endif()
```

`ERHE_XR_LIBRARY` is decided per Gradle flavor (see `doc/quest.md`). Embree is
x86-only, so `bvh` is the raytrace backend; mimalloc and Tracy both port to
Android but add linker and network setup and are left off.

### The application

`ERHE_ANDROID_APP` selects the one application of an Android build tree:
`editor` (the default, what `android-project/` builds) or `power_deluxe`. Give each
its own build tree, since the options above stay in the cache.

With `power_deluxe`:

- Physics, ray tracing, glTF and USD are forced to `none`, and miniaudio is
  built.
- The minimum is API 29. Geogram calls `backtrace()`, which needs API 33;
  power_deluxe does not link it, and it and the libraries of `src/erhe/` that
  nothing of power_deluxe links are left out of the default target.
- It links `erhe::text_renderer` in place of `erhe::renderer`
  (`doc/erhe/renderer.md` "Dependencies"), and `Port_mapping` tells
  `not_available`.
- `power_deluxe_agent` and `power_deluxe_sim` are not built.

`android-power_deluxe/` packages it ("Power Deluxe package"). CMake alone makes the
library, with the CMake and Ninja of the SDK, from the root of the repository:

```sh
$ANDROID_HOME/cmake/3.22.1/bin/cmake -G Ninja -S . -B build_android_power_deluxe \
    -DCMAKE_MAKE_PROGRAM=$ANDROID_HOME/cmake/3.22.1/bin/ninja \
    -DCMAKE_TOOLCHAIN_FILE=$ANDROID_HOME/ndk/28.2.13676358/build/cmake/android.toolchain.cmake \
    -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-29 -DANDROID_STL=c++_static \
    -DCMAKE_BUILD_TYPE=RelWithDebInfo -DERHE_ANDROID_APP=power_deluxe \
    -DPython3_EXECUTABLE=$(command -v python3)
$ANDROID_HOME/cmake/3.22.1/bin/cmake --build build_android_power_deluxe --target power_deluxe
```

### Power Deluxe package

`android-power_deluxe/` is a Gradle project of its own, for tablets, with its own
native build tree (`android-power_deluxe/app/.cxx/`). It has the application id
`com.neuresten.power_deluxe` (the Java package and `namespace` are `org.erhe.power_deluxe`) and
needs API 29, Vulkan 1.1, a touch screen and arm64. It targets API 36, its release build
is not debuggable, and its version name and code come from the version in the root
`CMakeLists.txt`.
Its Java sources are those of `android-project/app/src/main/java/`, and it is
built with the Gradle wrapper of `android-project/`.
`scripts/power_deluxe_android.py` builds it and drives a device over adb:

```sh
python3 scripts/power_deluxe_android.py build            # --release, --manual <file>, --jobs <n>, --verbose
python3 scripts/power_deluxe_android.py install          # --release
python3 scripts/power_deluxe_android.py run --wait refused --screenshot frame.png --pull-log log.txt
python3 scripts/power_deluxe_android.py run -- --frames 10 --screenshot logs/frame.png
python3 scripts/power_deluxe_android.py stop
python3 scripts/power_deluxe_android.py log              # logs/log.txt of the device, or log <file>
python3 scripts/power_deluxe_android.py uninstall --yes  # deletes the saved games
```

- An APK that the script builds is the application `com.neuresten.power_deluxe.dev`, "Power Deluxe
  Dev" (`-PpowerDeluxeLocal`), so that it installs beside the version of the Play store; the bundle
  has the store's id and name. `install`, `run`, `stop`, `log` and `uninstall` act on the Dev application.
- The SDK and JDK are those of "Toolchain": `ANDROID_HOME` and `JAVA_HOME`, or
  else the usual places.
- With more than one device, the commands that use one need `--device <serial>`
  or `ANDROID_SERIAL`.
- The arguments of power_deluxe after `--` go through the extra `args` of the intent.
  Only a debug build takes them, since any application can start the activity
  (`PowerDeluxeActivity.getArguments()`); `run` refuses them for a release build.
- `run` starts power_deluxe again (`am start -S`) and succeeds when a line that this
  start logs under the tag `erhe` matches `--wait`. Without `--wait` that is
  "The graphics device is ready", which `erhe::graphics::Device` logs when
  nothing can refuse the device any more. It fails when the Vulkan device is refused, the process
  crashes, `main()` returns or the process ends before that, or `--timeout`
  seconds (60) pass. A refusal is printed with its reasons. The log of the
  device is not cleared.
- `--screenshot` of `run` is what the screen shows after the wait; the one after
  `--` is made by power_deluxe.
- The arguments after `--` are the command line (`ErheActivity.getArguments()`),
  split at white space without quoting, so none of them holds white space. A
  relative path starts at the internal storage. What power_deluxe prints to stderr
  about its arguments is dropped by Android.
- A process can stay alive after `main()` returned.
- `run --wait refused -- --vulkan-disable nonsense` shows what a device that can
  not be used shows: a message box with the reasons, after which the program
  ends. The option sets `ERHE_VULKAN_DISABLE`, since Android starts the program
  without an environment of the caller.
- `log`, `--pull-log` and `run-as` reach the files of a debug build only.
- The log is in logcat, under the tag `erhe`, and in `logs/log.txt` of the
  internal storage (`erhe::log::Log_file::always`).
- `scripts/test_power_deluxe_android.py` tests what needs no device (ctest
  `test_power_deluxe_android`).
- The CI job `build-power_deluxe-android` builds the debug APK and keeps it as an
  artifact.
- `targetSdk` is 36. `compileSdk` has to be that or newer, and is the platform
  `platforms;android-37.0`, which a fresh Android Studio installs.
- The version name is the `VERSION` of `project()` in the root
  `CMakeLists.txt`, and the version code is made from it (0.1.0 is 100).
- `-PpowerDeluxeVersionCode=<n>` sets another version code,
  `-PnativeCompileJobs=<n>` limits the compilers, and
  `-PpythonExecutable=<path>` names the Python.
- `android:appCategory="game"` keeps the landscape orientation on Android 16,
  which ignores it for other applications on large screens.
- The debug build has unoptimized native code; the release build is
  `RelWithDebInfo` with `ERHE_PACKAGE_BUILD`. Neither holds a Vulkan validation layer.
- The release build is signed with the key that `android-power_deluxe/keystore.properties`
  names (`storeFile`, `storePassword`, `keyAlias`, `keyPassword`), and with the debug key
  when there is no such file. git ignores the file and `*.jks`. A device takes an update
  only with the key of the installed package.
- The library of the release build names source files from the root of the
  repository and below `cpm/`. OpenSSL, which vcpkg builds, holds paths of the
  build machine all the same: its engine and module directories, below the build
  tree that first built it (vcpkg keeps built packages for later trees), and its
  compiler line, which names the NDK.
- `density` is not in `configChanges`, so a change of the display size in the
  settings of the system ends the program. SDL reads the scale of the display
  only at the start: it would have to call `SDL_SetDisplayContentScale()` for
  the new density, and its Java side to send that also when the surface keeps
  its size. Power Deluxe handles the scale event that would follow.
- The adaptive launcher icon centers the 512 x 512 Play listing icon
  (`drawable-nodpi/power_deluxe_play_icon.png`) in the visible 72 dp of its 108 dp layer.

#### Google Play

Put the upload key settings in the ignored `android-power_deluxe/keystore.properties`.
For a key and store with the same password, point to a single-line password file
outside the checkout. Use forward slashes on Windows.

```properties
storeFile=/path/to/upload-keystore.jks
passwordFile=/path/to/upload-keystore.password
keyAlias=upload
```

Run `py -3 scripts/power_deluxe_android.py build --bundle` on Windows
(`python3` on other hosts). This requires the signing settings and writes
`android-power_deluxe/app/build/outputs/bundle/release/app-release.aab`.
Use `--manual <file>` to include the manual. For another upload of the same
version, pass `--version-code <n>` with a code higher than the last upload.

#### The whole screen

The bars of the system are hidden and power_deluxe draws and takes taps up to the edges of the
screen. SDL reports as unsafe also the strips along the edges where the swipes of the system
start (about 30 dp on each side), although a tap there reaches the program.
`PowerDeluxeActivity` makes a `PowerDeluxeSurface` (`android-power_deluxe/app/src/main/java/`), which
gives SDL only the bars in sight and the cutout of a camera (from API level 30 on; SDL gives
no insets below it). They are subclasses in the project of power_deluxe, since `android-project/`
is a mirror of the SDL fork.

#### The manual

```
python3 scripts/power_deluxe_android_manual.py --power_deluxe <desktop program>
python3 scripts/power_deluxe_android.py build --release --manual build/power_deluxe_android_manual/manual.html
```

`ManualActivity` shows `doc/manual.html` in a `WebView`, over the game: a
browser cannot open a file of another application. It has a process of its own,
`:manual`, so that the memory of the web view goes when it is closed. Links to
the web go to the browser. The Menu has the button Manual only when the package
has the file (`power_deluxe.md` "The manual").

#### Program files

Power Deluxe reads plain files, so its files are copied out of the APK.

1. `erhe_install_program()` in `src/power_deluxe/CMakeLists.txt` says what the
   program reads, for this package and for the desktop ones. On Android it
   writes that list to the file that `ERHE_ANDROID_PROGRAM_FILES` names.
2. `scripts/android_program_files.py`, which Gradle runs after the native
   build, puts those of the files that git tracks into the assets below
   `program/`, with the content of the working tree, the licence texts and
   `erhe_package.txt`. The asset `program_files.txt` lists them with their
   SHA-256, after a line with the version. `doc/manual.html` is there when the
   build has one ("The manual").
3. `erhe::file::enter_program_directories()` finds that asset and makes
   `program/` of the internal storage hold the files. `program_files.txt` in
   that directory is the stamp. When it equals the asset, nothing is copied.
   Otherwise the directory is removed and copied again, the stamp first out and
   last in, so an interrupted copy is repeated at the next start. A package
   without the asset fails the start with a message in logcat: the build with
   `ERHE_ANDROID_APP=power_deluxe` defines `ERHE_ANDROID_PACKAGE_HAS_PROGRAM_FILES`
   for `erhe::file`. The editor is built without it and has no such files.

`program/` is then the resource root, and the internal storage is the user root
and the working directory (`doc/erhe/file.md` "Program directories"). So what
the user has survives an update: `state/power_deluxe/`, and the copies in
`config/power_deluxe/` and `res/power_deluxe/` of the files that the program saved,
which are read in place of the shipped ones.

#### Package size

The release APK is 22.5 MB (1 MB is 10^6 bytes):

| Part | In the APK | Unpacked |
|---|---|---|
| `lib/arm64-v8a/libmain.so`, stored as is (9.7 MB when deflated) | 21.33 | 21.33 |
| `assets/program/res/fonts/` (Material Design Icons 0.59, the two text fonts 0.22) | 0.82 | 1.69 |
| `assets/program/res/power_deluxe/` (the two images 0.09) | 0.15 | 0.25 |
| `classes.dex` | 0.10 | 0.10 |
| Third party notices, licence, file list | 0.08 | 0.38 |
| Configuration, shaders, manifest, resources, icon | 0.01 | 0.02 |
| Zip headers, alignment, signature | 0.03 | - |

The release build exports from the library only what Java calls
(`src/power_deluxe/android_exports.map`) and packs its relocations, which takes 11 MB
off it. So a stack trace that the program itself logs has addresses without names;
the library with debug information gives them (`llvm-symbolizer`).

In the library:

| Sections | MB |
|---|---|
| `.text` | 14.22 |
| `.rodata` | 3.68 |
| Unwind tables: `.eh_frame`, `.eh_frame_hdr`, `.gcc_except_table` | 2.34 |
| `.data.rel.ro` | 0.77 |
| Relocations: `.rela.dyn`, `.rela.plt` | 0.20 |
| Exported symbols: `.dynsym`, `.dynstr`, `.gnu.hash` | 0.02 |

The shares of the code, measured with every symbol exported (18.14 MB of `.text`):

| Code (`.text`) by source | MB | Code (`.text`) by source | MB |
|---|---|---|---|
| OpenSSL | 2.76 | HarfBuzz | 0.97 |
| SPIRV-Tools | 2.74 | Dear ImGui | 0.81 |
| `src/power_deluxe` | 2.10 | libc++, libc++abi | 0.54 |
| glslang | 1.57 | FreeType | 0.48 |
| `erhe::graphics` | 1.20 | cpptrace, libdwarf | 0.44 |
| Basis Universal | 1.00 | miniaudio | 0.38 |
| SDL | 0.97 | mango | 0.36 |

The largest data are tables of OpenSSL's elliptic curves (0.68 MB) and of the
Basis transcoder (0.49 MB).

To measure again, delete `android-power_deluxe/app/.cxx/` and
`android-power_deluxe/app/build/` (packaging an APK again leaves the space of the old
library in it), build with `--release`, and read:

- the parts: `unzip -lv` of `app/build/outputs/apk/release/app-release.apk`;
- the sections: `llvm-size -A` (of the NDK) of the `libmain.so` in the APK;
- the code by source: `llvm-dwarfdump --debug-info --recurse-depth=0` of
  `app/build/intermediates/cmake/release/obj/arm64-v8a/libmain.so`, adding up
  the `DW_AT_ranges` of each `DW_AT_name`, without the ranges at address 0.

### The application is a shared library

`src/editor/CMakeLists.txt` and `src/power_deluxe/CMakeLists.txt` emit `libmain.so`
on Android (the SDL Java shim `dlopen`s it) and link the NDK system libraries `log` and `android`:

```cmake
if (ERHE_TARGET_OS_ANDROID)
    add_library(${_target} SHARED)
    set_target_properties(${_target} PROPERTIES OUTPUT_NAME "main")
    target_link_libraries(${_target} PRIVATE log android)
else()
    add_executable(${_target})
endif()
```

`src/editor/main.cpp` includes `<SDL3/SDL_main.h>` so SDL's macro magic
redirects `main` to `SDL_main`, which the Java shim invokes. The header is
header-only and safe on every desktop platform too. `src/power_deluxe/main.cpp`
includes it on Android only.

The secondary executables (`net-test`, `example`, `hello_swap`, `bfxr`)
expect a console `main` and are not packaged into the APK, so
`src/CMakeLists.txt` gates them off on Android.

### Gradle to CMake

`android-project/app/build.gradle` points `externalNativeBuild.cmake.path` at
erhe's top-level `CMakeLists.txt` (there is no `jni/` scaffold), and keeps
`abiFilters 'arm64-v8a'`.

The APK needs `org.libsdl.app.SDLActivity` and friends in its Java classpath,
and SDL3 ships them inside the CPM-fetched source. Rather than vendoring them
(which would go stale relative to the C side), Gradle hands CMake a stable
output path through `-DERHE_ANDROID_SDL_JAVA_OUTPUT=${project.buildDir}/sdl-java`
and CMake copies the sources there:

```cmake
if (ERHE_TARGET_OS_ANDROID AND sdl_SOURCE_DIR AND DEFINED ERHE_ANDROID_SDL_JAVA_OUTPUT)
    file(COPY "${sdl_SOURCE_DIR}/android-project/app/src/main/java/org/libsdl"
         DESTINATION "${ERHE_ANDROID_SDL_JAVA_OUTPUT}/org")
endif ()
```

Gradle reads the same path with `java.srcDir` - **`srcDir`, not
`srcDirs +=`**, which would add the path twice and fail with duplicate-class
errors - and makes `compileJavaWithJavac` depend on `externalNativeBuild` so
the files exist before Java compilation runs. Note the CPM package name is
`sdl`, so the source directory variable is `sdl_SOURCE_DIR`, not
`SDL3_SOURCE_DIR`.

### Dependencies that need an Android branch

- **geogram**: the fork ships `VORPALINE_PLATFORM=Android-generic` only, not
  an aarch64-specific variant.
- **Python interpreter**: `find_package(Python3)` on Windows finds the
  Microsoft Store stub, so Gradle resolves the real interpreter with
  `py -3 -c "import sys; print(sys.executable)"` and forwards it as
  `-DPython3_EXECUTABLE=...`.
- **mango**: upstream `source/mango/core/cpuinfo.cpp` includes
  `<cpu-features.h>` on Android and its CMake does not supply it, so the root
  `CMakeLists.txt` adds
  `${ANDROID_NDK}/sources/android/cpufeatures/cpu-features.c` and the matching
  include path to the `mango-core` target after fetching mango.
- **erhe::net**: `net_os.hpp` and `src/erhe/net/CMakeLists.txt` enable the
  Linux / macOS POSIX socket path on `ERHE_OS_ANDROID` /
  `ERHE_TARGET_OS_ANDROID` as well.

Things that are fine unchanged, and are worth knowing when a build breaks:
simdjson auto-detects NEON on arm64, httplib needs only `<sys/socket.h>`,
`erhe_codegen` runs Python on the *host* during a cross-compile, and the icon
font download runs on the host at configure time.

### Manifest

`android-project/app/src/main/AndroidManifest.xml` declares the library name
SDL3's loader checks and the Vulkan requirements:

```xml
<meta-data android:name="android.app.lib_name" android:value="main" />

<uses-feature android:glEsVersion="0x00020000" android:required="false" />
<uses-feature android:name="android.hardware.vulkan.version"
              android:version="0x00400003" android:required="true" />
<uses-feature android:name="android.hardware.vulkan.level"
              android:version="1" android:required="true" />
```

The activity element names `ErheActivity`, erhe's `SDLActivity` subclass.

### Toolchain

Both flavors (`mobile` and `quest`) build with the same toolchain:

| Component | Version | Pinned by |
|---|---|---|
| Gradle (wrapper) | 8.14.5 | `android-project/gradle/wrapper/gradle-wrapper.properties` |
| Android Gradle Plugin | 8.13.2 | `android-project/build.gradle`, `android-power_deluxe/build.gradle` |
| JDK | Android Studio's bundled JetBrains Runtime (`jbr`, JDK 25) | runs Gradle 8.14.5 + AGP 8.13.2 |
| SDK package `ndk;28.2.13676358` | NDK r28c | `ndkVersion` in `android-project/app/build.gradle` |
| SDK package `cmake;3.22.1` | 3.22.1 | AGP 8.13 default (no `cmake.version` in `build.gradle`) |
| SDK package `platforms;android-36` | API 36 | `compileSdkVersion` |
| SDK package `platforms;android-37.0` | API 37 | `compileSdkVersion` of `android-power_deluxe/`, which needs no `android-36` |
| SDK package `build-tools;35.0.0` | 35.0.0 | AGP 8.13 default |
| SDK package `platform-tools` | any | `adb` for install / launch |
| Python 3 | any | build-time codegen (`Python3_EXECUTABLE`, below) |

AGP 8.13.2 is the newest AGP that keeps the legacy variant API that
`app/build.gradle` uses for asset, validation-layer and HWASan staging; AGP
9.x drops it and requires Gradle 9.x, so the Gradle / AGP pair is not
upgraded independently.

`ANDROID_HOME` names the SDK root and `JAVA_HOME` the JDK. Android Studio's
default SDK root and bundled JDK per host:

| Host | SDK root | JDK (`JAVA_HOME`) |
|---|---|---|
| Windows | `%LOCALAPPDATA%\Android\Sdk` | `C:\Program Files\Android\Android Studio\jbr` |
| macOS | `$HOME/Library/Android/sdk` | `/Applications/Android Studio.app/Contents/jbr/Contents/Home` |
| Linux | `$HOME/Android/Sdk` | `<android-studio>/jbr` |

A fresh Android Studio install (its setup wizard) puts only
`platform-tools`, the emulator and the newest platform and build-tools into
the SDK root. The NDK, CMake, the pinned platform and build-tools above and
the "Android SDK Command-line Tools" are not installed, so install them as
below before the first build.

The SDK packages install from Android Studio (Settings > SDK Manager > SDK
Tools, "Show Package Details") or from the command line with `sdkmanager`,
which ships in the "Android SDK Command-line Tools" package. Without that
package, download `commandlinetools-<os>-<build>_latest.zip` from
<https://developer.android.com/studio#command-line-tools-only> and unpack its
`cmdline-tools` directory as `$ANDROID_HOME/cmdline-tools/latest`, then:

```sh
export JAVA_HOME=<android-studio>/jbr
export ANDROID_HOME=<sdk-root>
SDKM=$ANDROID_HOME/cmdline-tools/latest/bin/sdkmanager
yes | $SDKM --licenses
$SDKM --install "ndk;28.2.13676358" "cmake;3.22.1" "platforms;android-36" "build-tools;35.0.0" "platform-tools"
```

With the SDK license accepted, AGP downloads a missing platform or
build-tools package on the first build by itself; the NDK and CMake are best
installed up front.

On macOS the whole setup after a fresh Android Studio install is, from a
shell in an empty scratch directory (the zip name carries a build number:
take the current one from the download page, or the newest
`commandlinetools-mac-*` entry in
<https://dl.google.com/android/repository/repository2-3.xml>, whose
`<checksum>` is the zip's SHA-1):

```sh
export JAVA_HOME="/Applications/Android Studio.app/Contents/jbr/Contents/Home"
export ANDROID_HOME="$HOME/Library/Android/sdk"
curl -sSLO https://dl.google.com/android/repository/commandlinetools-mac-<build>_latest.zip
shasum commandlinetools-mac-<build>_latest.zip      # compare with the <checksum>
unzip -q commandlinetools-mac-<build>_latest.zip
mkdir -p "$ANDROID_HOME/cmdline-tools"
mv cmdline-tools "$ANDROID_HOME/cmdline-tools/latest"
SDKM="$ANDROID_HOME/cmdline-tools/latest/bin/sdkmanager"
yes | "$SDKM" --licenses
"$SDKM" --install "ndk;28.2.13676358" "cmake;3.22.1" "platforms;android-36" "build-tools;35.0.0" "platform-tools"
"$SDKM" --list_installed
```

Instead of the zip, Android Studio installs the same packages: Settings >
Languages & Frameworks > Android SDK > SDK Tools, tick "Show Package
Details", then "NDK (Side by side)" 28.2.13676358, "CMake" 3.22.1 and
"Android SDK Command-line Tools"; SDK Platforms tab, "Android 16.0" (API
36). `sdkmanager` prints `test: : integer expression expected` from its
launcher script on macOS; the message is harmless. The Python 3 that comes
with Xcode (`/usr/bin/python3`) is enough for the build-time codegen and
for the Quest helper scripts.

On Linux Android Studio is a tarball unpacked anywhere (`<android-studio>`,
for example `~/Applications/android-studio`); its wizard puts the SDK in
`$HOME/Android/Sdk` and accepts the SDK license there. The setup is the
macOS one with these values:

```sh
export JAVA_HOME=<android-studio>/jbr
export ANDROID_HOME="$HOME/Android/Sdk"
curl -sSLO https://dl.google.com/android/repository/commandlinetools-linux-<build>_latest.zip
sha1sum commandlinetools-linux-<build>_latest.zip    # compare with the <checksum>
```

then the same `unzip`, `mv` and `sdkmanager` lines. The distribution's
`python3` serves the codegen and the helper scripts. adb reaches a USB device
only when udev gives the user access to it:
`python3 scripts/setup_android_udev_linux.py` (it re-runs itself through
sudo; `--dry-run` shows what it does) writes
`/etc/udev/rules.d/51-android.rules` with a rule for the Quest (USB vendor
id `2833`) that gives group `plugdev` access, reloads the rules and checks
that the user is in that group. Without the rule `adb devices` lists the
headset as `no permissions`.

On Windows the wrapper scripts in `scripts/` probe for `ANDROID_HOME` and
`JAVA_HOME`; `doc/quest.md` lists their invocations. On Linux and macOS
there is no wrapper: run `gradlew` from `android-project/` with both
variables exported, for example
`./gradlew assembleQuestRelease -PpythonExecutable=$(command -v python3)`.
`build.gradle` resolves Python through `py -3`, which exists only on Windows;
`-PpythonExecutable` names the interpreter elsewhere.

## Runtime adaptations

### Bootstrap: a writable working directory

`src/editor/main.cpp` chdirs to `SDL_GetAndroidInternalStoragePath()` on
Android before `editor::run_editor()`, so every relative write
(`spirv_cache/...`, generated ini files) lands in `/data/data/<pkg>/files/`.
`erhe::file::enter_program_directories()` does nothing in the editor, and the
paths of `erhe::file` "Program directories" stay as they are: the resources are
in the APK. In power_deluxe it sets the working directory ("Program files").

`erhe::file::ensure_directory_exists("spirv_cache")` runs before `Spirv_cache`
construction - useful on every platform, mandatory on Android because internal
storage starts empty.

### Asset reads through `SDL_IOFromFile`

`erhe::file::read()` has an Android branch that opens through
`SDL_IOFromFile(path, "rb")`. SDL3 routes paths that do not start with `/` to
AAssetManager, so existing relative paths
(`config/editor/editor_settings.json`, `res/shaders/standard.vert`, ...) keep
working with no pre-extraction step.
`check_is_existing_non_empty_regular_file` has a parallel Android branch using
`SDL_IOFromFile` + `SDL_GetIOSize` instead of `std::filesystem::exists`, which
avoids auditing every caller.

### Logging to logcat

`erhe::log` uses spdlog's `android_sink_mt("erhe")` instead of
`basic_file_sink_mt("logs/log.txt")` on Android: no file I/O for logs, no
`logs/` directory, and output under the logcat tag `erhe`. The rest of the
sink wiring is identical. `Log_file::always`, which power_deluxe passes to
`initialize_log_sinks()`, writes `logs/log.txt` too.

### Lifecycle

`Context_window` carries `m_paused` and `m_swapchain_dirty` (plain
`std::atomic<bool>` flags, not a lock-free data structure), and
`Context_window::sdl_event_filter` - attached with `SDL_AddEventWatch` -
handles:

- `SDL_EVENT_WILL_ENTER_BACKGROUND` / `SDL_EVENT_DID_ENTER_BACKGROUND`: set
  `m_paused`.
- `SDL_EVENT_WILL_ENTER_FOREGROUND` / `SDL_EVENT_DID_ENTER_FOREGROUND`: clear
  `m_paused`, set `m_swapchain_dirty`.
- `SDL_EVENT_RENDER_DEVICE_RESET`: set `m_swapchain_dirty`.

`Editor::run()` early-outs while `is_paused()` (`SDL_Delay(50); continue;`)
and calls `Device::recreate_surface_for_new_window()` on
`consume_swapchain_dirty()`.

The Java side of SDL only queues that the activity pauses or resumes. SDL sends
the events when the program pumps events, so the watch runs inside
`poll_events()`, on the thread of `main()`, and the flags are set before
`poll_events()` returns. Nothing waits for that thread: a frame that is being
drawn when the activity pauses can lose its surface
(`VK_ERROR_SURFACE_LOST_KHR`), which the swapchain takes as "no image". With
`SDL_HINT_ANDROID_BLOCK_ON_PAUSE` at its default `"1"`, `poll_events()` does not
return until the activity is resumed; `Background_polling::running` sets it to
`"0"`, and each poll then waits 0.1 s (`doc/erhe/window.md` "Background").
Power Deluxe does that (`doc/power_deluxe.md` "In the background"). SDL resumes only
when the new `ANativeWindow` is there. A window that lost the focus, such as
under the notification shade or in a split screen, is not paused.
The events, and what each one means for the `ANativeWindow`:

| event | state |
| --- | --- |
| `SDL_EVENT_TERMINATING` | the OS is killing the app; last chance to save state. |
| `SDL_EVENT_LOW_MEMORY` | free caches if possible. |
| `SDL_EVENT_WILL_ENTER_BACKGROUND` | about to pause; the `ANativeWindow` is about to become invalid. |
| `SDL_EVENT_DID_ENTER_BACKGROUND` | paused; the surface is invalid. |
| `SDL_EVENT_WILL_ENTER_FOREGROUND` | about to resume; CPU is available, but a new `ANativeWindow` may not exist yet. |
| `SDL_EVENT_DID_ENTER_FOREGROUND` | interactive; a fresh `ANativeWindow` is bound and `SDL_Vulkan_CreateSurface` will succeed. |
| `SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED` / `SDL_EVENT_WINDOW_RESIZED` | rotation; triggers the standard swapchain rebuild. |
| `SDL_EVENT_RENDER_DEVICE_RESET` | Vulkan device reset (rare on Android). |
| `SDL_EVENT_RENDER_DEVICE_LOST` | unrecoverable. |

### Surface recreate on resume

`Surface_impl::recreate_for_new_window()` (Vulkan; the GL, Metal and null
backends return false from the public
`Device::recreate_surface_for_new_window()`) does:

1. `Device_impl::wait_idle()`, so the GPU no longer touches the old swapchain
   images.
2. `Swapchain_impl::reset_for_new_surface()` - the C++ `Swapchain` (and
   `Swapchain_impl`) instance **stays alive**; only its Vulkan-side state is
   dropped. It recycles per-slot fences and semaphores (including a
   `present_semaphore` left over from a SURFACE_LOST early return), drains
   present-history fences, frees old swapchain garbage, and finally calls
   `vkDestroySwapchainKHR`.
3. `vkDestroySurfaceKHR` - synchronous, because per the Vulkan spec every
   `VkSwapchainKHR` derived from a `VkSurfaceKHR` must be destroyed first.
4. `SDL_Vulkan_CreateSurface` over the freshly bound `ANativeWindow`.
5. `use_physical_device` re-queries surface formats, present modes and
   capabilities against the new `VkSurfaceKHR`.
6. The next `Swapchain_impl::wait_frame` / `init_swapchain` pass creates the
   actual `VkSwapchainKHR`.

**Keeping the `Swapchain` C++ identity stable across the rebuild is what makes
it safe without a separate cache-invalidation pass.** `Render_pass` objects
created against a swapchain - most importantly
`Window_imgui_host::m_render_pass`, but any other swapchain-targeted
`Render_pass` cached anywhere - hold a raw `Swapchain*` inside
`Render_pass_impl::m_swapchain` and dereference it every frame to acquire a
framebuffer. Destroying and re-creating the `unique_ptr<Swapchain>` leaves
those raw pointers dangling, and the driver then dereferences stale state on
the next indirect draw. The `Base_render_pipeline` cache and the bindless
texture heap descriptor set are keyed on format and hold no swapchain-derived
handles, so they survive the rebuild with no explicit invalidation.

During background, `vkQueuePresentKHR` returns `VK_ERROR_SURFACE_LOST_KHR`,
the swapchain marks itself invalid, and the loop logs "Could not obtain
swapchain image, skipping frame" while paused; the resume path then logs
`Surface_impl::recreate_for_new_window() OK`.

### The files this touches

- `src/editor/main.cpp` - chdir on Android.
- `src/erhe/file/erhe_file/file.{hpp,cpp}` - Android `read()` branch, the
  AAssetManager-aware existence check.
- `src/erhe/file/erhe_file/program_directories.cpp` -
  `enter_program_directories()`, which enters nothing for the editor.
- `src/erhe/file/erhe_file/android_program_files.cpp` - the program files of
  power_deluxe.
- `src/erhe/log/erhe_log/log.cpp` - `android_sink_mt`.
- `src/editor/editor.cpp` - `spirv_cache/` creation, the main-loop pause
  check, the `consume_swapchain_dirty()` -> recreate + resize path.
- `src/erhe/window/erhe_window/sdl_window.{hpp,cpp}` - the event filter, the
  two flags and their accessors.
- `src/erhe/graphics/erhe_graphics/vulkan/vulkan_surface.{hpp,cpp}` -
  `Surface_impl::recreate_for_new_window()`.
- `src/erhe/graphics/erhe_graphics/vulkan/vulkan_swapchain.{hpp,cpp}` -
  `Swapchain_impl::reset_for_new_surface()` and the shared
  `release_resources()` helper the destructor and the reset path share.

## Verifying a change on device

```bat
scripts\build_android.bat mobile
adb install -r android-project\app\build\outputs\apk\mobile\debug\app-mobile-debug.apk
adb logcat -c
adb shell am start -n org.libsdl.app/org.libsdl.app.ErheActivity
adb logcat -v time --pid=$(adb shell pidof org.libsdl.app)
```

What to check, top to bottom:

1. The editor's startup UI renders and ImGui windows are visible.
2. Home to background and resume to foreground cycles cleanly: no SIGSEGV, no
   fatal log, `Surface_impl::recreate_for_new_window() OK` on each resume, and
   a stable process PID across cycles.
3. SURFACE_LOST while backgrounded is non-fatal.

## Future work

- [Android: full editor on a phone](plans/android.md) - touch input, the soft
  keyboard, DPI scaling, driver shader issues, the package id.
