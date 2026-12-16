# LightWave-style keyframing / timeline: outstanding work (issue #243 follow-up)

Status: in progress

This plan extends `doc/editor/editor.md` "Keyframing" and "Frames".
The LightWave 2025 "Animating" and "DopeTrack" workflows are references
for scope, scene markers and editing keys on the strip.

A glTF transform channel keys a whole path (translation, rotation or scale).
A property channel keys the whole property. Choose the properties of each
item in its `Keying_request` (`animation/animation_keying.hpp`).

## Outstanding pieces

### 2. Keying: command, hotkey and scope

- Register Create Key and Delete Key as editor commands with default bindings
  that work with the Animation window closed. Share `insert_keys()` and
  `make_delete_keys_operation()` with the toolbar and property rows.
- Scope choice, as in LightWave's Create Key dialog: selected items (current
  behavior), current item and descendants, all animated items. Remember the
  last choice.

### 3. Autokey: further modes and persistence

- Offer an "Existing" mode of `make_autokey_operation()` that updates
  only keys already present on the edited properties at the playhead.
- Decide whether autokey in a scene without an edit target should create
  one as `insert_keys()` does.
- Persist the session's autokey mode in the editor settings.

### 4. Scene markers on the strip

Named, user-placed markers (Shift+double-click, like the DopeTrack), always
visible regardless of selection, highlighted when the playhead reaches them.
Decide when implementing whether they are stored per animation or per scene,
and how they round-trip through glTF save / load.

### 5. DopeTrack-style key manipulation on the strip

Swipe-select keys on the strip, drag to move, Alt-drag to copy, right-click
menu (copy / paste / delete). Reuses the curve editor's `animation_edit`
helpers and `Animation_edit_operation` unchanged.
