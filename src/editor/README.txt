erhe editor: a 3D scene editor, to make and change shapes, materials and
scenes and to play with their physics. It is experimental.

STARTING
Unpack the whole archive first, and keep the program in the directory that it
came in. Windows and Linux need a graphics driver with Vulkan.

Windows
  Start editor.exe. The program is not signed with a certificate of a vendor:
  when SmartScreen says "Windows protected your PC", choose "More info" and
  "Run anyway".
  The editor needs a processor with AVX2.

macOS (Apple silicon, macOS 26 or newer)
  Open editor.app. The first start is refused, because the program is not
  signed with a certificate of a vendor. Choose "Done" in that message (not
  "Move to Trash"), then open System Settings, "Privacy & Security", scroll
  down to "Security" and choose "Open Anyway". The button is there for about
  an hour after the refused start.

Linux (x86-64 with AVX2, glibc 2.39 or newer: Ubuntu 24.04, Debian 13,
Fedora 40)
  Run ./editor in the unpacked directory.

MANUAL
Open doc/manual.html in a web browser. On macOS it is inside the program:
right-click editor.app, choose "Show Package Contents", then open
Contents/Resources/doc/manual.html. On Linux, unpack into a normal folder, not
/tmp or a hidden one: some browsers cannot open the file there.

YOUR FILES
  Windows  %LOCALAPPDATA%\erhe\editor
  macOS    ~/Library/Application Support/erhe/editor
  Linux    ~/.local/share/erhe/editor
           ($XDG_DATA_HOME/erhe/editor when XDG_DATA_HOME is set)
Settings and saved scenes are kept there.

PROBLEMS
Report them at https://github.com/tksuoran/erhe/issues
with the log file: logs/log.txt in the directory above.
