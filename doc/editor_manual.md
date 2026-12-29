# The erhe Editor Manual

Stability: experimental

<!-- The text of the manual that the packages of the editor have. scripts/editor_manual.py takes its pictures and checks it.
What the bold names, the keys and the comments in this file mean is told in doc/power_deluxe.md "The manual". Pictures are only in the built manual. -->

This is the manual of the erhe editor<!-- version -->, a program for making 3D scenes. You put shapes into a scene,
move and change them, give them materials, and let physics act on them. It can also change meshes with subdivision,
Conway operators, and Booleans, and it has node graphs for shapes and textures.

The editor is experimental. What it does and how it looks still change, and a later version may not be able to open a
file that this version has saved. Keep copies of what you make, and do not use the editor for work that you cannot
afford to lose.

This manual covers the basics. If you have ten minutes, start the editor and follow [A first session](#a-first-session).
[What else is in the editor](#what-else-is-in-the-editor) lists the parts that the manual does not explain yet.

In this manual, words in bold are names that you see on the screen: a window, a button, or a menu item.
**Window > Settings** means: open the menu **Window** and choose **Settings**.

## Starting

Unpack the whole archive that you downloaded, and start the program `editor` in the unpacked folder. Leave the other
files beside it, because the editor needs them. It writes nothing into this folder: your scenes and settings go to
[a folder of your own](#where-your-files-are).

- Windows: start `editor.exe`. If Windows says that it protected your PC, choose "More info" and "Run anyway".
- Linux: open a terminal in the unpacked folder and enter `./editor`.
- macOS: open `editor.app`. The first start is refused. Close the message with "Done", then open "Privacy &
  Security" in the System Settings and choose "Open Anyway".

The file `README.txt` in the archive says more about these messages and about the systems that the editor runs on. On
Windows and Linux, the graphics card needs a driver with Vulkan. If the editor does not start, install the latest
driver first.

The first start takes longer than later ones, because the editor prepares its programs for your graphics card. Now and
then this happens again when you use something for the first time.

You can also start the editor from a terminal with options. `--help` lists them, and `--version` prints the version.

### Where your files are

Your scenes, your settings, and the log are in one folder. This manual calls it your folder.

| System | Folder |
| --- | --- |
| Linux | `~/.local/share/erhe/editor` |
| Windows | `%LOCALAPPDATA%\erhe\editor` |
| macOS | `~/Library/Application Support/erhe/editor` |

Your scenes are in `res/editor/scenes` inside it. Copy this folder now and then to keep your work safe.

## A first session

This chapter takes you once through the editor, from an empty scene to a saved one. It takes about ten minutes.

### 1. The empty scene

<!-- picture: start: The editor after its start. -->

The large window on the right is a viewport: it shows the scene through a camera. The scene is called Default Scene. It
has one light and one camera, and nothing else. What you see is the grid. Its thick lines are one meter apart,
and the numbers count the meters from the center of the scene.

### 2. Add something to look at

Click **Add Default Scene** at the top of the **Operations** window. A floor appears, with six solids on it.

<!-- picture: default-scene: The scene with the floor and the solids. The **Scene Hierarchy** window on the left lists them all. -->

### 3. Look around

Move the pointer over the viewport.

1. Drag with the right mouse button to turn the camera.
2. Hold <kbd>W</kbd>, <kbd>A</kbd>, <kbd>S</kbd>, or <kbd>D</kbd> to move forward, left, backward, or right.
   <kbd>Q</kbd> moves up, and <kbd>E</kbd> moves down.
3. Turn the mouse wheel to move closer or farther away.

If a key does nothing, see [When something goes wrong](#when-something-goes-wrong).

### 4. Select a solid

Click the octahedron, the solid that looks like two pyramids set base to base. If you no longer see it, click the row
**octahedron** in the **Scene Hierarchy** window instead. Then move the pointer over the viewport and press
<kbd>F</kbd>: the camera goes to what is selected. Turn the wheel to step back, until you see some of the other solids
too.

<!-- picture: selected: The octahedron is selected. -->

The octahedron now has a yellow outline, and its row in **Scene Hierarchy** is highlighted. Everything that a scene
contains is called an item: the solids and the floor, but also the light and the camera.

### 5. Move it

The colored handles on the octahedron move, turn, and scale it. The strip of icons at the bottom of the viewport is the
hotbar, from which you choose tools.

1. With the pointer over the viewport, press <kbd>1</kbd>. This chooses the first tool of the hotbar, which moves
   things.
2. Drag the green arrow up (the arrow, not the small box above it). The octahedron rises above the floor. While you
   drag, the numbers beside **Translation** in the **Transform** window change.

<!-- picture: moved: The octahedron hangs in the air. The second number of **Translation** is its height in meters. -->

### 6. Undo and redo

Press <kbd>Ctrl+Z</kbd>, and the octahedron is back on the floor. Press <kbd>Ctrl+Y</kbd>, and it hangs in the air
again. You can undo as many steps as you like, one after another.

<!-- picture: undo-redo: The octahedron after undo and after redo. -->

### 7. Make it rounder

With the octahedron still selected, scroll down in the **Operations** window to **Subdivision**, and click
**Catmull-Clark**. Instead of scrolling, you can type "catmull" into the field named **Filter**.

<!-- picture: subdivided: The octahedron after one step of subdivision. -->

The octahedron has more and smaller faces now, and it is rounder. Each further click would make it rounder still. One
is enough for this session.

### 8. Add a ring of gold

Shapes that you can put into a scene again and again are called brushes.

1. In **Scene Hierarchy**, click the small arrow in front of **Brushes**. A list of shapes opens.
2. Drag **torus** from the list into the viewport. The ring follows the pointer and stands on whatever is below it.
   Let go over an empty place on the floor.

<!-- picture: brush-drag: Dragging the **torus** to the floor. -->

3. Click the arrow in front of **Materials**, and drag **Gold** from that list onto the ring.

<!-- picture: gold: The ring is made of gold now. -->

### 9. Let it fall

1. Click **Play** in the **Physics** window, at the bottom left. The octahedron drops to the floor, and the ring falls
   over.
2. Click **Revert**. Everything is back where it was.

<!-- picture: physics: The scene before **Play**, and after the fall. -->

### 10. Save the scene, and open it again

1. Give the scene a name of its own: right-click the row **Default Scene** in **Scene Hierarchy**, choose **Rename**,
   enter First Scene, and press <kbd>Enter</kbd>.
2. Choose **Commands > File > Save glTF (erhe)**. The editor does not ask where to save. It takes the name of the scene
   as the name of the file.
3. Find the file: in the **Asset Browser** window at the top left, click the arrow in front of **editor**, and then the
   one in front of **scenes**.

<!-- picture: saved: The saved file in the **Asset Browser**. -->

4. Close the scene: right-click its row in **Scene Hierarchy**, and choose **Close**. The viewport is empty now.
5. Right-click **First Scene.glb** in the **Asset Browser**, and choose the first entry, **Load scene**, which has the
   place of the file after it. The scene opens in the empty viewport, which may show it from far away and from another
   side.
6. Click the row **octahedron** in **Scene Hierarchy**, move the pointer over the viewport, and press <kbd>F</kbd>.

<!-- picture: opened: The opened scene, after <kbd>F</kbd>. -->

This is the end of the first session. The rest of the manual goes through the same things again, with more detail.

## The screen

The picture of [step 4](#4-select-a-solid) shows all the windows that are open at the first start.

- The viewport shows the scene. Its tab has the name of the scene. The row of buttons above the picture belongs to
  it; point at a button to see what it does. The colored axes at the top right show which way you are looking.
- **Scene Hierarchy** lists all items of the scene, and the scene's own collections, such as **Materials** and
  **Brushes**. An item can have others below it, its children, which move with it.
- **Asset Browser** lists the files that you can use: under **scenes** the scenes that you have saved, and under
  **assets** other files. Both are empty at first. Click **Scan** after you have copied a file into one of these
  folders.
- **Operations** has the buttons that change what is selected. The chapter
  [Operations on meshes](#operations-on-meshes) is about them.
- **Properties** shows the values of the selected item, such as its name, and you can change them there.
- **Transform** shows the place, the rotation, and the size of the selected item, and has the settings of the tools
  that change them.
- **Physics** starts and stops physics.

At the top of the screen is the menu bar. **File** has only one item, **Exit**, which ends the editor. If a scene has
changes that are not saved, the editor first asks whether to save them. The commands that save and open scenes
are in **Commands > File**. **Commands** has all other commands too, ordered by subject. **Window** lists all windows,
and **Help** has this manual.

### Arranging the windows

- To close a window, click the cross on its tab. To open it again, choose it in the **Window** menu. Choosing an open
  window there closes it.
- To move a window, drag its tab. Blue marks appear while you drag. Let go over one of them to dock the window at that
  place, or anywhere else to let it float.
- To change the size of docked windows, drag the line between them.

The editor remembers the arrangement. There is no command that brings the first one back. To get it, exit from the
editor, delete the file `config/editor/desktop_window_imgui_host_imgui.ini` in
[your folder](#where-your-files-are), and start the editor again.

### The hotbar

<!-- picture: hotbar: The hotbar. The highlighted icon is the tool in use. -->

The hotbar appears at the bottom of the viewport while the pointer is over it. To choose a tool, click its icon, or
press its number. You can change what is in the hotbar. When you first start the editor, it has these tools, from left to
right:

| Key | Tool |
| --- | --- |
| <kbd>1</kbd> | Move |
| <kbd>2</kbd> | Rotate |
| <kbd>3</kbd> | Scale |
| <kbd>4</kbd> | Place brushes |
| <kbd>5</kbd> to <kbd>0</kbd> | Paint foliage, shape terrain, paint navigation areas, paint materials, paint bone weights, paint colors |
| none | Drag things while physics runs; this is the tool at the start |
| none | Select |

To change the hotbar, choose **Window > Inventory**. The **Inventory** window shows the places of the hotbar under
"Hotbar", and all tools under "Tools". Drag its lower right corner to make it wide enough for the whole icons.

- Drag a tool to a place. You can also drag a brush or a material there from **Scene Hierarchy**.
- Drag one place onto another to exchange the two.
- Right-click a place to empty it.

The number keys belong to the places: <kbd>1</kbd> always chooses the first one, whatever is there. Where this manual names
a number, it means the hotbar as it is at first.

If the hotbar covers something, press <kbd>Space</kbd> with the pointer over the viewport to hide it. It stays hidden
until you press <kbd>Space</kbd> again.

## Moving the camera

All of this works while the pointer is over a viewport.

- Drag with the right mouse button to look around from where you are.
- <kbd>W</kbd>, <kbd>A</kbd>, <kbd>S</kbd>, and <kbd>D</kbd> move the camera, as in many games. <kbd>Q</kbd> and
  <kbd>E</kbd> move it up and down.
- Point at something, hold <kbd>Alt</kbd>, and drag with the right button to go around it. Hold <kbd>Alt</kbd> and drag
  with the middle button to slide sideways and up or down.
- The wheel moves the camera toward the pointer or away from it.
- <kbd>F</kbd> brings what is selected into view. Use it when you are lost.
- Click one of the colored circles at the top right of the viewport to look along that axis.

### Several views

**Window > Open Four View** divides the viewport into four: from above, from the front, from the right, and the view
that you had, at the bottom right. To go back to that one, close the other three with the crosses
on their tabs. Their cameras **Top**, **Front**, and **Right** stay in the scene; you can delete them.

<!-- picture: four-view: Four views of the same scene. -->

<kbd>F1</kbd> opens one more viewport. At first it looks through the same camera as the other one, so the two move
together. To give it another camera, click the third button above its picture, and choose one in the
**Scene and Camera** window.

The second button opens **Visual Style**. Turn on **Edge Lines** under **Default Style** there to see the edges of all
faces.

<!-- picture: visual-style: The **Visual Style** window, with **Edge Lines** turned on. -->

## Scenes, items, and selection

### Selecting

- Click an item in the viewport, or its row in **Scene Hierarchy**. A second click on the same row clears the
  selection.
- Hold <kbd>Ctrl</kbd> and click to add an item to the selection or to take it out again. On a Mac, hold Command for a
  row in **Scene Hierarchy**.
- <kbd>Escape</kbd> clears the selection. <kbd>Shift+Escape</kbd> brings the last one back.

A row with yellow text in **Scene Hierarchy** is the item that you selected last, even if it is no longer selected.
Some commands, such as pasting, still use it.

### Changing, copying, deleting

The groups at the bottom of **Properties** are closed at first; click one to open it. When several items are selected, a
change applies to all of them.

- <kbd>Ctrl+D</kbd> duplicates the selected items. The copy is at the same place as the original, which stays selected:
  move the original away, and you see the copy.
- <kbd>Ctrl+C</kbd> copies, and <kbd>Ctrl+X</kbd> cuts. To paste at a certain place, press <kbd>Escape</kbd> so that
  nothing is selected, right-click the place in the viewport, and choose **Paste**. The copy becomes a child of the item
  that you clicked, such as the floor. <kbd>Ctrl+V</kbd> also pastes, but it puts the copy below the item that you
  selected last, where it can be hidden inside the original.
- <kbd>Delete</kbd> deletes the selected items.
- <kbd>Ctrl+Z</kbd> takes back the last change, and <kbd>Ctrl+Y</kbd> does it again. **Add Default Scene** counts as three
  changes: the lights, the solids, and the floor.

A right-click on an item, in the viewport or in **Scene Hierarchy**, opens a menu with these and other commands. In
**Scene Hierarchy** it also has **Rename**.

### Several scenes

**Commands > Create > Scene** makes a new scene. It has a camera and no light. Every open scene has a
**Scene Hierarchy** window and a viewport of its own. They lie on top of one another, and you change between them with
their tabs. A command applies to the scene that you used last.

To close a scene, right-click its row, the first one in **Scene Hierarchy**, and choose **Close**. Undo does not bring
the scene back. If it has changes that are not saved, the editor asks first: "Save" saves the scene and closes it,
"Don't Save" closes it without the changes, and "Cancel" keeps it open. With several scenes open, the editor may also ask
about a scene that you have not changed.

## Moving, turning, and scaling

Select something, and handles appear on it. At the start, you see the handles of all three tools at once. When you
choose another tool in the hotbar, the handles of the previous one go away.

<!-- picture: handles: The handles of the three tools. -->

- Move: drag an arrow to move along one axis, or one of the colored quarter circles in the middle to move in a
  plane.
- Rotate: drag a ring to turn around its axis.
- Scale: drag a small box to stretch along one axis, or the white middle to change the whole size.

Red is the X axis, green is Y, which points up, and blue is Z.

For exact values, use the numbers in the **Transform** window: **Translation** is the place in meters, **Rotation** has
the angles in degrees, and **Scale** has the size, where 1 is the original one. Drag a number to change it, or
double-click it, type a new one, and press <kbd>Enter</kbd>.

By default, the handles follow the axes of the scene. To let them follow the axes of the item, choose "Local" beside
**Coordinate System**.

### Snapping

To move or turn in steps, hold <kbd>Ctrl</kbd> while you drag a handle.

To do so without the key, turn on **Move Snap** or **Rotate Snap** above the viewport: the buttons with a ruler and with
an angle. The list beside each button has the size of a step, in meters for moving and in degrees for turning. <kbd>Ctrl</kbd>
uses the same sizes.

## Making content

### Ready-made solids

**Add Default Scene** in **Operations** adds a floor and six solids. It also adds lights, unless the scene has lights
besides the one of the first start. The buttons below it, such as **Platonic Solids** and **Toruses**, each add a set of shapes. The buttons whose names begin with
"Fetch" download large scenes that others have made. Read the line about the license below each button first.

### Brushes

The brushes are in **Scene Hierarchy** under **Brushes**: a few simple shapes, the **Platonic Solids**, and the
**Johnson Solids**. There are two ways to place one:

- Drag it from the list into the viewport. It stands on the surface below the pointer: the floor, another item, or the
  grid if there is nothing else.
- To place several, click the brush in the list and press <kbd>4</kbd> with the pointer over the viewport. The shape now
  follows the pointer, and each right-click places one. Press <kbd>1</kbd> when you are done.

To make a brush from a shape of your own, select the shape and choose **Commands > Create > Brush from Selection**.

### Shapes with sizes of your choice

**Window > Create** opens the **Create** window. Under "Meshes" it has **UV Sphere**, **Cone**, **Capsule**, **Torus**,
and **Box**.

1. The window opens in a narrow place. Drag its tab over the viewport to let it float, and drag its lower right corner
   to make it larger.
2. Press <kbd>Escape</kbd> in the viewport, and then click a shape in the **Create** window. Yellow lines in the
   viewport show how it will look.
3. Set its sizes below the buttons. They are in meters, and the first ones are large: the ready-made solids measure
   between a quarter and a half of a meter. Drag a slider, or hold <kbd>Ctrl</kbd> (Command
   on a Mac), click it, and type a number. The lines follow.
4. Click **Create Instance**.

<!-- picture: create: Making a small torus. The yellow lines are the preview. -->

The new shape is at the center of the scene. If you selected something before, the shape is at that item instead, as its
child.

The same window makes a **Light** or a **Camera**. They also appear at the center of the scene. Click the row of the
new item at the end of **Scene Hierarchy**, and move it to where you want it.

### Materials

Open **Materials** in **Scene Hierarchy**, and drag a material onto a shape. To make a new one, choose
**Commands > Create > Material**. Click a material in the list to change its color and other values in **Properties**.
All shapes with that material change at once.

## Operations on meshes

A mesh is the surface of a shape, made of flat faces. The **Operations** window has many buttons that change the mesh of
the selected item. The field **Filter** in the middle of the window finds a button by its name. Undo takes every
operation back, so you can simply try them.

The groups **Edit**, **Selection**, **Components**, and **Normals** are mostly for single vertices, edges, and faces,
which this manual does not cover yet. The groups below them work on whole shapes.

- **Subdivision**: **Catmull-Clark** divides every face and makes the shape round. **Sqrt3**
  divides every face into triangles.
- **Conway**: these operators, named after the mathematician John Conway, make new shapes from old ones. **Kis**
  divides every face into triangles that meet in its middle, **Dual** exchanges faces and corners, **Ambo** and
  **Truncate** cut off the corners, and **Chamfer** cuts off the edges. Some of the buttons have a slider above them,
  which sets how far they go. The one above **Kis**, for example, raises the middle of each face to a pyramid.

<!-- picture: operations: A cube, and what one click on each button makes of it. The edges are shown with **Edge Lines**. -->

Two operators after one another give more: try **Truncate** and then **Kis**.

### Booleans

Booleans combine two shapes. They are in the menu, not in the **Operations** window.

1. Move two shapes so that they overlap.
2. Click the first one, hold <kbd>Ctrl</kbd>, and click the second one.
3. Choose **Commands > Geometry > CSG**, and one of these:
   - **Union** joins them.
   - **Difference** cuts the first shape out of the second.
   - **Intersection** keeps only what both have in common.

<!-- picture: booleans: A cube and an octahedron, and the three ways to combine them. The octahedron was selected first. -->

The result takes the place of the second shape, and the first one is gone.

## Physics

The ready-made solids, the brushes that you place, and the shapes of the **Create** window have a weight, and they fall,
roll, and bump into one another while physics runs. The floor stays where it is.

- Click **Play** in the **Physics** window, or press <kbd>Ctrl+F6</kbd>. The viewport has a button for it too, beside
  the word "Physics".
- While physics runs, you cannot edit the scene, and most buttons are gray.
- **Stop** ends it and keeps everything where it is now. This is one change, which undo takes back.
- **Revert**, or <kbd>Ctrl+Shift+F6</kbd>, ends it and puts everything back to where it was.

While physics runs, you can take hold of an item and throw it: point at it, and drag with the right mouse button. This
needs the second tool from the right in the hotbar, which is the one in use when the editor starts. If you have chosen
another one since then, click its icon.

## Files

### Saving

**Commands > File > Save glTF (erhe)** saves the scene.

- The first time, the file gets the name of the scene, and goes to the folder with
  [your scenes](#where-your-files-are). To choose the name, rename the scene before you save it for the first time. If
  there is such a file already, the editor asks before it replaces it.
- After that, and also for a scene that you have opened from a file, it saves to the same file again without asking.
  Renaming the scene does not change that.

There are two commands because there are two uses:

- **Save glTF (erhe)** is for your own work. It also keeps what other programs do not understand, such as the brushes of
  the scene and the weights for physics. It does not keep the view: see [step 10](#10-save-the-scene-and-open-it-again).
- **Save glTF (standard)** is for taking a scene to another program. It asks for the name of a file, and leaves out what
  only this editor understands.

Both write glTF, a common file format for 3D scenes. Other programs can read the first kind as well; they pass over
what they do not know.

### Opening

- In the **Asset Browser**, right-click a file under **scenes**, and choose **Load scene**.
- Or choose **Commands > File > Load Scene**, and select a file anywhere on your computer. This also opens glTF files
  from other programs.

Beside a scene that you have opened, the editor keeps a file whose name ends in `.erhe_editor`, and at times two more
that end in `-shm` and `-wal`. It can make them again, so you need not copy them. The scene is the `.glb` file: open
that one.

A scene that you open does not replace the one you have. It opens beside it; see [Several scenes](#several-scenes).

To put a file from another program into your scene, copy it into the folder `res/editor/assets` in
[your folder](#where-your-files-are), click **Scan** in the **Asset Browser**, right-click the file, and choose
**Import**.

## Settings

**Window > Settings** opens the settings. They are in four groups, and **Filter** finds one by its name. The editor
applies a change at once and keeps it for the next start.

<!-- picture: settings: The settings of the **User Interface**. -->

- If the text is too small or too large, change **UI Font Size** under **User Interface**: drag the number, or
  double-click it and type a new one. It works like a zoom for the whole user interface: the windows and icons grow and
  shrink with the text.
- If the editor is slow, open **Graphics**, and choose **Low** in the list **Edit**. **Low**, **Medium**, and **High**
  are presets, which differ mostly in the shadows and in how smooth edges look. The values below the list belong to the
  chosen preset; a change there changes the preset.
- **Startup Configuration** and most of **Editor Settings** are for special cases. Leave them as they are unless you
  know what you are looking for.

## Keys and mouse

These are the keys that this manual uses. Those for the camera, the selection, and the tools work while the pointer is
over a viewport. On a Mac, Ctrl is the Control key, not Command, and Alt is Option. Only for a click on a row of
**Scene Hierarchy** or on a slider, hold Command in place of Ctrl there: Control and a click are a right click.

### The camera

| Keys | What they do |
| --- | --- |
| <kbd>Right Drag</kbd> <!-- keys: Fly_camera.turn_camera --> | Turn the camera |
| <kbd>W</kbd> <kbd>S</kbd> <!-- keys: Fly_camera.move_forward Fly_camera.move_backward --> | Move forward and backward |
| <kbd>A</kbd> <kbd>D</kbd> <!-- keys: Fly_camera.move_left Fly_camera.move_right --> | Move left and right |
| <kbd>Q</kbd> <kbd>E</kbd> <!-- keys: Fly_camera.move_up Fly_camera.move_down --> | Move up and down |
| <kbd>Alt+Right Drag</kbd> <!-- keys: Fly_camera.tumble --> | Go around the thing under the pointer |
| <kbd>Alt+Middle Drag</kbd> <!-- keys: Fly_camera.track --> | Slide sideways, up, and down |
| <kbd>Wheel</kbd> <!-- keys: Fly_camera.zoom_camera --> | Move closer or farther away |
| <kbd>F</kbd> <!-- keys: Fly_camera.frame --> | Bring what is selected into view |
| <kbd>F1</kbd> <!-- keys: Scene_views.open_new_viewport_scene_view --> | Open another viewport |

### Items

| Keys | What they do |
| --- | --- |
| <kbd>Left Click</kbd> <!-- keys: Selection.viewport_select --> | Select an item; with <kbd>Ctrl</kbd>, add it or take it out |
| <kbd>Right Click</kbd> <!-- keys: Viewport.context_menu --> | Open the menu of an item |
| <kbd>Escape</kbd> <!-- keys: Selection.clear --> | Clear the selection |
| <kbd>Shift+Escape</kbd> <!-- keys: Selection.restore --> | Bring the last selection back |
| <kbd>Ctrl+D</kbd> <!-- keys: Selection.duplicate --> | Duplicate |
| <kbd>Ctrl+C</kbd> <kbd>Ctrl+Insert</kbd> <!-- keys: Selection.copy --> | Copy |
| <kbd>Ctrl+X</kbd> <!-- keys: Selection.cut --> | Cut |
| <kbd>Ctrl+V</kbd> <kbd>Shift+Insert</kbd> <!-- keys: Clipboard.paste --> | Paste below the item that you selected last |
| <kbd>Delete</kbd> <!-- keys: Selection.delete --> | Delete |
| <kbd>Ctrl+Z</kbd> <!-- keys: undo --> | Undo |
| <kbd>Ctrl+Y</kbd> <!-- keys: redo --> | Redo |

### Tools

This is for the hotbar as it is at first; see [The hotbar](#the-hotbar).

| Keys | What they do |
| --- | --- |
| <kbd>1</kbd> <!-- keys: Hotbar.activate_slot_1 --> | Move |
| <kbd>2</kbd> <!-- keys: Hotbar.activate_slot_2 --> | Rotate |
| <kbd>3</kbd> <!-- keys: Hotbar.activate_slot_3 --> | Scale |
| <kbd>4</kbd> <!-- keys: Hotbar.activate_slot_4 --> | Place brushes |
| <kbd>5</kbd> <kbd>6</kbd> <kbd>7</kbd> <kbd>8</kbd> <kbd>9</kbd> <kbd>0</kbd> <!-- keys: Hotbar.activate_slot_5 Hotbar.activate_slot_6 Hotbar.activate_slot_7 Hotbar.activate_slot_8 Hotbar.activate_slot_9 Hotbar.activate_slot_10 --> | The other tools of [the hotbar](#the-hotbar) that have a number |
| <kbd>Right Click</kbd> <!-- keys: Brush_tool.insert --> | With the tool for brushes: place the chosen one |
| <kbd>Space</kbd> <!-- keys: Hotbar.toggle_visibility --> | Hide the hotbar, or show it again |

### Physics keys

| Keys | What they do |
| --- | --- |
| <kbd>Ctrl+F6</kbd> <!-- keys: Physics.toggle_play --> | Play, or stop and keep the result |
| <kbd>Ctrl+Shift+F6</kbd> <!-- keys: Physics.revert --> | Stop and put everything back |
| <kbd>Right Drag</kbd> <!-- keys: Physics_tool.drag --> | With the physics tool: drag an item while physics runs |

### All keys, and how to change them

**Help > Input Bindings** opens a list of all the commands with their keys. It has more than this manual, and the names
in it are short and technical. The field at the top finds a command by its name or its key.

<!-- picture: input-bindings: The **Input Bindings** window. -->

To give a command another key:

1. Click **+** in its row. A small window opens.
2. Press the new key, and click **OK**.
3. To take the old key away, click the **x** behind it.

A red mark means that another command has the same key. Many commands share a key on
purpose, because they work at different times.
**Reset All** brings back the keys that the editor came with, and it does not ask first.

## What else is in the editor

The editor can do more than this manual explains. This chapter tells you what there is and where to find it, so that you
can look around by yourself. Later versions of the manual will have chapters about these subjects.

- Vertices, edges, and faces: The buttons **Point**, **Edge**, and **Face** above the viewport change what a click
  selects: parts of a mesh in place of whole items. Move the parts with the usual handles, or use the group
  **Components** in **Operations**, which can extrude, bevel, cut, bridge, and dissolve them. **Object** goes back to
  whole items.
- Normals: Normals decide where light makes a surface look smooth or sharp. The group **Normals** in **Operations** sets
  them, and **Corner** above the viewport selects them one by one.
- Geometry graphs: In **Geometry Graph**, you connect boxes with lines to build a shape from steps that you can change
  at any time. To make such a shape, right-click the scene in **Scene Hierarchy**, choose **Create > Graph Mesh**,
  right-click the new row, and choose **Open Editor**.
- Texture graphs: **Texture Graph** does the same for the pictures on a surface; begin with **Create > Graph Texture**.
  It can also read files of the program Material Maker, and **Material Maker Import** reports what it could take over.
- Level kit: the **Level Kit** window has parts for building game levels, such as walls, stairs, bridges, rocks, and
  trees. Drag one into the viewport. They have the size of real buildings, so step back with the wheel.
- Terrain and foliage: **Terrain** in the **Create** window makes a landscape. The tools of the hotbar shape it and put
  plants on it.
- Curves: **Commands > Create > Curve** makes a curve with points that you can move. You see it while its row in
  **Scene Hierarchy** is selected.
- Animation: **Animation** shows and changes the movement of items over time, and **Timeline** puts several animations
  one after another.
- USD: **Commands > File > Load Scene** also opens files of the USD format; choose "All files" in the window to see
  them. **Commands > File > Save glTF (erhe)** then writes such a scene back to its file as USD, not as glTF. The editor
  supports only a part of the format, so keep a copy of the file.
- Control by other programs: If you start the editor with the option `--mcp`, other programs on your computer can
  control it through MCP, the Model Context Protocol. Without the option, they cannot.

<!-- picture: level-kit: The **Level Kit** window. -->

## When something goes wrong

- A key does nothing: Move the pointer over the viewport. If you were typing in a field, click an empty place in the
  viewport first.
- The view shows nothing: Click an item in **Scene Hierarchy**, move the pointer over the viewport, and press
  <kbd>F</kbd>.
- A window is gone: Look for it in the **Window** menu. If it is open there, it may be behind another one: look at the
  tabs.
- The editor is slow: Choose the preset **Low**; see [Settings](#settings).
- A window looks odd, and nothing helps: Exit, rename [your folder](#where-your-files-are), and start again. The editor
  makes a new folder, and your scenes are still in the old one.

### Reporting a problem

Report problems at <https://github.com/tksuoran/erhe/issues>. You need a free GitHub account to write a report there.

Describe what you did, what you expected, and what happened. Attach the file `logs/log.txt` from your folder. Copy it
before you start the editor again, because every start begins a new log. If the problem has to do with a scene, attach
the file of the scene too. Everyone can read a report and its files, and the log contains the names of your folders:
look through it first if that matters to you.
