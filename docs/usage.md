# Using TALLY

## The first start

TALLY needs OpenAI's CLIP model to compare pictures. At the first start it
asks whether to download it (335 MB, once, checked by its SHA-256) into
`~/.local/share/tally/models/`. Without it TALLY can only wait: **Learn
again** (F5) asks once more.

Then it learns from your library:

- **B.LAIR_QT's library**, read only, from where B.LAIR_QT keeps it
  (`~/.local/share/blairqt/blairqt/library.sqlite3`, or its Flatpak's);
- **folders** you add in **Settings**, whose pictures have B.LAIR_QT's tags
  files next to them (a hidden `.<file name>.txt`, tags separated by spaces).

It reads each picture of the library once; after that only new and changed
ones. The line above the picture says how good its guesses are on your own
library (see [How it works](how-it-works.md#how-good-the-guesses-are)).

With no tagged library at all, TALLY suggests nothing by itself. The
[WD14 add-on](#the-wd14-add-on) does.

## Reviewing a folder

**Open folder…** (Ctrl+O) and its pictures fill the grid, its subfolders'
included. For the picture selected:

- **the tags**, most sure first, each with how sure TALLY is. Tags from WD14
  say so; a tag both give shows both numbers;
- **the most similar pictures of your library** below, and of this folder's
  pictures you have already reviewed. Selecting a tag marks the ones that
  have it: where the suggestion comes from.

Every picture you mark done helps with the rest of the folder at once: the
pictures still to review are guessed again with it among the similar ones.

The two sliders:

- **Show from** (35%): tags less sure than this are not shown;
- **Tick from** (70%): tags this sure are ticked already when you first open
  a picture.

**Tag by tag…**, next to the line that says how good the guesses are, says it
for each tag: how often it was shown, how often wrongly, how many of its
pictures were found. The ones most often wrong come first; a click on a
heading sorts by it. Select tags not worth having and **Never suggest**: TALLY
learns again without them. They join the patterns in **Settings**, and leaving
them out there brings them back.

Tick and untick (Space), add a tag by hand (with completion from your
library's tags; spaces become `_`), then:

| | |
|---|---|
| **Done ▶** | Ctrl+Enter: the ticked tags are accepted, on to the next |
| **Skip** | Ctrl+Shift+Enter: no tags for this one |
| **◀ Previous** / next | Alt+Left / Alt+Right |

Several pictures selected in the grid (Ctrl or Shift and click, Ctrl+A):

- **Accept the ticked tags of the selected pictures** marks them all done
  with their sure tags;
- a tag added by hand goes to every selected picture.

The stripe under a thumbnail says how far it got: green done, blue written,
purple copied, grey skipped. Review progress is kept: close TALLY and come
back to the same folder later.

### Warnings

- **The same file is already in B.LAIR_QT's library**: the very same bytes.
  Its tags are that copy's, at 100%. B.LAIR_QT's import would skip it (if it
  was imported from disk) or add a second copy (if it was downloaded).
- **This file is already in B.LAIR_QT's library**: the picture under review
  is one of the library's own; importing it again changes nothing there.

## Getting the tags into B.LAIR_QT

Two ways, for the pictures marked done.

**Write tags files…** (Ctrl+S) writes the accepted tags next to each picture,
in B.LAIR_QT's format. A tags file that is there already keeps what it has;
the new tags are added. Then, in B.LAIR_QT: the Library tab → **Import
files...** and choose the pictures.

**Move to B.LAIR_QT's folder…** (Ctrl+M) puts the pictures, with their tags
files, into a folder of B.LAIR_QT's library: the folder of the last time
(while it is inside B.LAIR_QT's folder), else B.LAIR_QT's download folder from
its settings, or its default `~/Pictures/blairqt`. One dialog:

- **Move**: the pictures leave the folder under review. On the same disk a
  move; on another disk a copy, checked byte for byte, and the original sent
  to the trash, never deleted outright;
- **Copy, keep the originals**: a checked copy; the original and its own tags
  file stay as they are;
- **Another folder…**.

A picture whose very same file is there under the same name is not copied
again: that one gets the tags.

When the folder is inside B.LAIR_QT's folder, the dialog also offers **Also
add them to B.LAIR_QT's library, with their tags** (ticked, and remembered).
TALLY then indexes each picture in B.LAIR_QT's library itself, the way
B.LAIR_QT's **Import files...** would: no import needed. A picture the
library has already gets only its new tags; the very same bytes imported from
disk before are left alone. A running B.LAIR_QT shows them after its next
search in the Library tab.

Without it, in B.LAIR_QT: **Import files...** and choose them in that folder:
a file inside B.LAIR_QT's folder is indexed where it lies, with its tags, not
copied.

Pictures already in B.LAIR_QT's library are left where they are.

## The WD14 add-on

**WD14 add-on…** in the toolbar. SmilingWolf's `wd-vit-tagger-v3` suggests
Danbooru's tags for what it sees in a picture, library or not. Turning it on
downloads it once (379 MB, checked), after asking. **Turn off** keeps its
files; **Remove its files** deletes them.

With it on:

- the grid fills first and WD14's tags join the pictures as it gets to them
  (on a CPU, a picture or two a second, once: they are kept);
- a picture you have not touched yet gets its newly sure tags ticked; one you
  changed is left alone;
- character tags count only from 85% (**Settings**): a name that is nearly
  right is a wrong one;
- the line above the picture also measures WD14 on your library: library
  alone, WD14 alone, and both together.

## Settings

- **Learn from B.LAIR_QT's library**, and where it is;
- **folders** to learn from as well;
- **similar pictures that vote** (10);
- **WD14's characters from** (85%);
- **patterns of tags never suggested**: tags about the file rather than the
  picture (`highres`, `*_commentary`, `*_request`…), as regular expressions.

**Appearance**: the system's theme, B.LAIR_QT's, or one of its twenty; the
language: the system's, B.LAIR_QT's, or English, Polish, German, Danish,
Russian, simplified Chinese or Japanese (after a restart).
