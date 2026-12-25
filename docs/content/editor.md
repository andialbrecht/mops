---
title: Editor
nav: Editor
group: Guide
summary: Window layout, shortcuts, status bar, monitor, script editor, and user scripts.
order: 10
---

# Editor

Wire nodes on the patch canvas to build a MIDI pipeline. Structural changes (adding nodes, drawing cables) rebuild the engine graph automatically after a short pause. Moving nodes does not rebuild; turning controls takes effect immediately without interrupting held notes.

## Window layout

| Area | Contents |
|---|---|
| **Title bar** (top) | Breadcrumb (**Patch** or **Patch › Node**), **Commands**, **All notes off** |
| **Macros** (below title bar) | The 16 DAW-automatable parameters |
| **Library** (left) | Node types grouped by category (canvas view only) |
| **Canvas** (center) | Patch graph; an empty default patch offers **Start with a script** |
| **Script** (below canvas) | Lua source of the selected node, including built-ins |
| **Inspector · Assistant** (right) | Controls for the selected node or macro, and the [Assistant](assistant.html) tab if configured |
| **Monitor** (bottom) | Live MIDI traffic, script `log()` output, and patch/script problems |
| **Status bar** (footer) | Problem count, running graph state, MIDI in/out indicators, dock toggles |

Status colors are consistent across the UI: **blue** = active/selected, **yellow** = unapplied changes, **red** = error, **green** = running.

## Shortcuts and commands

Press `Ctrl+K` (`⌘K` on macOS) to open **Commands** and run any action, add any node, or open a user script by name.

| Shortcut (`⌘` on macOS) | Action |
|---|---|
| `Ctrl+K` | Open Commands |
| `Space` (or double-click canvas) | Add a node at the pointer |
| `Enter` (or double-click node) | Expand the selected node's script to fill the center |
| `Esc` | Return from expanded script view to the canvas |
| `Ctrl+Enter` | Apply script changes |
| `Ctrl+S` | Save library script (or **Save to library** on a Script node) |
| `Ctrl+B` | Toggle Library |
| `Ctrl+E` | Toggle docked Script pane |
| `Ctrl+I` | Toggle Inspector |
| `Ctrl+L` | Toggle Assistant |
| `Ctrl+R` | Toggle right dock (active tab) |
| `Ctrl+J` | Toggle Monitor |
| `Ctrl+Shift+Enter` | Hide or restore all docks |
| `Ctrl+.` | All notes off |
| `Ctrl+` / `Ctrl−` / `Ctrl+0` | Increase / decrease / reset code font size |

## Status bar and monitor

The left side of the status bar always shows the **problem count** and what the engine is **actually running**:

- **Green dot** (`3 nodes · running`): the running graph matches the editor.
- **Yellow dot** (`changes not applied` or `running the previous patch`): the editor differs from the running graph.
- **Problem count**: click to open the **Problems** tab in the monitor; click an entry to select the affected node and open its script.

The **Monitor** logs incoming and outgoing MIDI events with their channel (`ch 3`). The **in** and **out** dots on the status bar flash on activity; when the monitor is closed, its toggle button shows the count of arriving lines.

## Dock layout and persistence

Drag borders to resize docks; use the status-bar switches or shortcuts to toggle them. Docks never open, close, or collapse automatically (errors badge the status bar instead). Clicking a macro opens the inspector for that macro.

The canvas view and the expanded script view store independent dock states:
- Canvas defaults: Library, docked Script, and Inspector open; Monitor closed.
- Expanded script defaults: Inspector and Monitor (on the **Log** tab) open.

Narrowing the window shrinks open docks down to minimum widths rather than closing them, and restores their widths when widened. Layout preferences (dock sizes, visibility, code font size, macro strip, minimap) are saved per user in `editor.settings` alongside your user scripts — never inside patch files. Delete `editor.settings` to reset to defaults.

## Script editor

Selecting any node shows its Lua source below the canvas. Lines declaring controls (`params.x = Knob(...)`) display live value badges at the end of the line.

- **Built-in nodes** open read-only. Click **Edit a copy…** to save an editable copy to your user library and convert the selected node to that new type in place (preserving cables and knob values).
- **Expanded view** (`Enter`, double-click, or the expand button) puts the script in the center with the Inspector beside it and the Monitor's **Log** tab below.

The header above the code identifies whether you are editing a patch-local script (`script in this patch · <id>`) or a shared library script (`<file> · your script`).

| Control | Action |
|---|---|
| **Apply** (`Ctrl+Enter`) | Compile and run the current code (highlighted yellow when unapplied) |
| **Auto apply** | Recompile automatically while typing (off by default) |
| **Revert** | Restore the last applied version (undoable with `Ctrl+Z`) |

Editing a script does not interrupt audio; the node continues running the last applied version until you apply. Syntax errors appear inline while typing; compile and runtime errors appear on apply.

## User scripts

User scripts appear in the Library under their declared `node.category` (or **Scripts** if omitted), marked with **✎**. Editing a user script updates every instance of that node type across all patches that use it.

**Creating or opening a user script:**
- **+ New script** at the top of the Library (or via Commands)
- **✎** next to any user script in the Library (or **Open …** in Commands)
- Select a node of that type on the canvas

**Header actions above the code:**

| Action | Behavior |
|---|---|
| **Save** (`Ctrl+S`) | Write file, rescan library, and rebuild nodes of this type in the open patch |
| **Save as…** | Save a copy under a new file/type name |
| **Rename…** | Rename the file and node type, updating nodes in the open patch |
| **Delete** | Delete the file from the library |
| **Save to library** | *(Script node only)* Move a patch-local script into the library and convert the node to `user.<name>` without leaving a copy behind |

The filename becomes the node type ID prefixed with `user.` (e.g. `arp.lua` → `user.arp`), keeping user types separate from built-ins. Allowed filename characters: letters, digits, dots, dashes, underscores. The display name in the Library comes from `node.name`.

Unsaved edits to a library script are kept in memory while the window stays open even if you select another node. Deleting a type still used by a patch produces a compile error naming the missing type; renaming updates the open patch automatically, while other saved patches must be updated manually.

### Script folder

User scripts are plain `.lua` files stored in:

| OS | Folder |
|---|---|
| macOS | `~/Library/Application Support/mops/scripts` |
| Linux | `~/.config/mops/scripts` |
| Windows | `%APPDATA%\mops\scripts` |

You can edit or share files directly in this folder. mops rescans it whenever the window regains focus (doing nothing if files are unchanged, so playback is not interrupted). If a file changes on disk while you have unsaved edits in the editor, mops warns you instead of overwriting either version. Scripts that fail to compile remain saved and are listed at the bottom of the Library.
