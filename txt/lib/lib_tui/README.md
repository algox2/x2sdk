## lib_tui - Full-screen terminal scenes: a tree of boxes and text rebuilt each frame, laid out, and painted as a cell diff
<a href="#lib_tui"></a>

lib_tui draws a full-screen terminal app the way a React component renders:
each frame the app builds its whole scene again from its own state, and the
library writes to the terminal only the cells that changed.

- A scene is a tree of nodes, rebuilt between `BeginFrame` and `EndFrame`.  A
  box lays out its children left to right or top to bottom, each taking a
  fixed number of cells or a flex share of the rest; a text shows lines with
  SGR color escapes, wrapped or cut, scrolled; the input line shows the line
  lib_rl edits.  A node may have a border with a title.  A node may have a
  head row (`head`), items a line each that its first row inside shows in
  gray two spaces apart, as many as fit whole, while the text scrolls in the
  rows below.
- A node's id stays the same from frame to frame, so the focus and where each
  text is scrolled outlive the frame.  A text follows its end as lines arrive
  until it is scrolled up; a selected line stays in view and shows on a blue
  background (lib_tui.FDb.selbg).  A scrolled-up text keeps the line at its
  top when the app changes the text in one place per frame: lines inserted
  or removed above the rows shown move none of them.
  `LineShownQ` tells whether a line of a text shows, by its last paint and
  its scroll, so an app moves a cursor among the lines in view.
- `EndFrame` lays the tree out over the terminal, paints a grid of cells, and
  writes each run of cells that differs from what the terminal shows, inside
  one synchronized update; the cell after a character that is not ASCII
  starts with an absolute cursor move, so a terminal that draws the character
  wider or narrower than the library counts shifts no later cell.  `Render`
  paints the grid alone, and `FlushTo` appends the bytes a flush writes, for a test.
- `Begin` takes the terminal: raw mode with signals off, the alternate screen,
  standard input in the event loop, prlog lines into `logline`; `End` gives it
  back, and so does the library's cleanup when the process ends.
- The app reads keys with `ReadInput` and `NextKey`, keeps those it binds, and
  hands the rest to `HandleKey`: Ctrl-F zooms the focused node (or an input's
  target) to the whole screen with no border, so the terminal selects its
  text, under a top line naming the keys (the app's `zoomhint` in their place); in
  zoom, Esc or Ctrl-F returns and gives the focus back, `v` opens the text in
  the editor, the scroll keys scroll, and no other key acts.  An app may show
  one more node in zoom below the zoomed one, such as its command window
  (`zoomwith`), and give it the focus: keys then go to that node, and Esc
  hides it.
  Out of zoom, `v` opens a focused text in the editor, Ctrl-L repaints every
  cell, the scroll keys scroll the focused text or the input's target, and the
  input line takes the rest.  `^` and `$` scroll a text to its top and end, and Space a page down.
  An app that binds every key itself acts through `ScrollFocus` (the focused
  text, the zoomed one or the input's target, by rows or pages) and
  `EditFocus` (the zoomed or focused text in the editor), and never calls
  `HandleKey`.
  A lone Esc is a key once no byte follows it within 30 ms, and lib_rl decodes
  C-v as PgDn and M-v as PgUp, ESC and another printable byte as M-<byte>, and
  ESC O P or ESC [11~ as F1.
  `Begin` turns on the terminal's bracketed paste: a paste arrives as paste
  keys, never as keys, and `HandleKey` puts its text (`PasteText`) into the
  input line through `lib_rl::ApplyPaste`, which joins line breaks into spaces
  and drops the characters a terminal draws nothing for, so a pasted newline
  never ends the line.
- `EditText` hands the terminal to `$VISUAL`, else `$EDITOR`, else vi, on a
  temporary file of the text with its colors taken out, and takes it back.
- A cell's attribute, `lib_tui.Attr`, holds its colors and flags; 0 is the
  terminal's default.
- Widths count UTF-8 characters, two columns for a character Unicode marks
  East Asian Wide or Fullwidth (wide East Asian characters and most emoji),
  none for a combining mark or an escape.

Caveats: the screen size is read each frame, and `ResizedQ` says when it
changed, so an app that calls it from a timer step draws again on a resize
(the library catches no SIGWINCH); a 24-bit color escape shows in the
default color.

lltui -ui is the first app.
