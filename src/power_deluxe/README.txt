power_deluxe: a turn-based strategy game on a map of hexagons, played against bots
or against people over a network. It is experimental.

STARTING
Unpack the whole archive first, and keep the program in the directory that it
came in. Windows and Linux need a graphics driver with Vulkan.

Windows
  Start power_deluxe.exe. The program is not signed with a certificate of a
  vendor: when SmartScreen says "Windows protected your PC", choose "More
  info" and "Run anyway".

macOS (Apple silicon, macOS 26 or newer)
  Open power_deluxe.app. The first start is refused, because the program is not
  signed with a certificate of a vendor. Choose "Done" in that message (not
  "Move to Trash"), then open System Settings, "Privacy & Security", scroll
  down to "Security" and choose "Open Anyway". The button is there for about
  an hour after the refused start.

Linux (x86-64 with AVX2, glibc 2.39 or newer: Ubuntu 24.04, Debian 13,
Fedora 40)
  Run ./power_deluxe in the unpacked directory.
  To add the game to your application menu, run python3 install_launcher.py
  there. Run it again if you move the directory.

MANUAL
Open doc/manual.html in a web browser. On macOS it is inside the program:
right-click power_deluxe.app, choose "Show Package Contents", then open
Contents/Resources/doc/manual.html. On Linux, unpack into a normal folder, not
/tmp or a hidden one: some browsers cannot open the file there.

YOUR FILES
  Windows  %LOCALAPPDATA%\erhe\power_deluxe
  macOS    ~/Library/Application Support/erhe/power_deluxe
  Linux    ~/.local/share/erhe/power_deluxe
           ($XDG_DATA_HOME/erhe/power_deluxe when XDG_DATA_HOME is set)
Settings and recorded games are kept there.

PROBLEMS
Report them at https://github.com/tksuoran/erhe/issues
with the log file: logs/log.txt in the directory above.
