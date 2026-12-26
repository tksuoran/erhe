bfxr: makes sound effects for games. It is a version of bfxr2 by Stephen
Lavelle. It is experimental.

STARTING
Unpack the whole archive first, and keep the program in the directory that it
came in. Windows and Linux need a graphics driver with Vulkan.

Windows
  Start bfxr.exe. The program is not signed with a certificate of a vendor:
  when SmartScreen says "Windows protected your PC", choose "More info" and
  "Run anyway".

macOS (Apple silicon, macOS 26 or newer)
  Open bfxr.app. The first start is refused, because the program is not
  signed with a certificate of a vendor. Choose "Done" in that message (not
  "Move to Trash"), then open System Settings, "Privacy & Security", scroll
  down to "Security" and choose "Open Anyway". The button is there for about
  an hour after the refused start.

Linux (x86-64 with AVX2, glibc 2.39 or newer: Ubuntu 24.04, Debian 13,
Fedora 40)
  Run ./bfxr in the unpacked directory.

MANUAL
There is no manual yet.

YOUR FILES
  Windows  %LOCALAPPDATA%\erhe\bfxr
  macOS    ~/Library/Application Support/erhe/bfxr
  Linux    ~/.local/share/erhe/bfxr
           ($XDG_DATA_HOME/erhe/bfxr when XDG_DATA_HOME is set)
Sounds are not kept by themselves: save the ones that you want to keep, in a
place that you choose.

PROBLEMS
Report them at https://github.com/tksuoran/erhe/issues
with the log file: logs/log.txt in the directory above.
