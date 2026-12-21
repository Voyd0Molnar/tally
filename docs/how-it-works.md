# How it works

## Pictures as numbers

Every picture becomes 512 numbers from the image half of OpenAI's CLIP
(ViT-B/32), such that pictures that look alike get numbers that point the
same way. The preprocessing is CLIP's: the shorter side scaled to 224 pixels,
the middle 224×224 cut out, colours normalised by CLIP's mean and deviation.
The vectors are L2-normalised, so the similarity of two pictures is the dot
product of their vectors (cosine similarity, 1 = the same).

TALLY runs the model with ONNX Runtime. The file is OpenAI's weights turned
into ONNX by `tools/export_clip_onnx.py`; its outputs match PyTorch's to
2·10⁻⁵. Pictures are decoded by Qt, which scales a little differently from
PIL: the same picture gets a cosine of 0.986–0.998 against the Python
pipeline's vector, where different pictures get 0.7 or less.

Each vector is kept in TALLY's cache with the file's size, modification time
and MD5, and read again only when the file changes.

## Tags from the neighbours

For a picture, TALLY takes the 10 most similar pictures of the library (the
picture itself left out, when it is one of them) and lets them vote. A nearer
picture counts more:

    weight_i = exp(20 · (similarity_i − best similarity)),  normalised to sum 1

A tag's confidence is the sum of the weights of the neighbours that have it:
70% means the pictures carrying it make up 70% of the weighted vote. At most
30 tags are kept, none under 10%; the window shows those from **Show from**.

Tags about the file rather than the picture never count: `highres`,
`absurdres`, `*_commentary`, `*_request`, `*_id`, `commission`… (the list is
in the settings, as regular expressions matched against the whole tag).

A picture whose MD5 is that of a library picture is the same file: its tags
are that picture's, at 100%, and the neighbours are not asked.

### What each tag looks like

Ten neighbours say little about a tag that few pictures have. From 150 tagged
pictures on, TALLY also learns what the pictures of each tag have in common: a
linear classifier for every tag (ridge regression on the CLIP vectors, all
tags solved at once), counted each time you learn, in seconds.

A tag's confidence is then put together from three things: the neighbours'
vote, how well the picture fits the tag, and how many pictures have the tag.
How much each counts is learnt from your library, on pictures left out of
their own guess, so the confidence reads as a probability: of the tags shown
at 60%, about 60% are right. A tag can now be suggested although none of the
10 neighbours has it, and one a single neighbour has can be left out.

No guess from the library is 100% sure any more, only a copy of a library
picture is: with **Tick from** at 100%, next to nothing but copies is ticked.

In a smaller library the neighbours alone find more, and only they are asked.

### The pictures you review vote too

A picture you mark done (or write, move or copy) joins the voters at once,
with the tags you accepted and those its tags file had already: the next
pictures of the folder are guessed from your own answers too, without
**Learn again**. Twenty photos of one evening: after the first few, the rest
know what you called them.

Only the pictures not reviewed yet are guessed again, and only those the
new voter is near enough to count for. One you looked at without changing
anything gets its sure tags ticked again; one you changed keeps what you
ticked. Skipped, or with every tag taken back, a picture stops voting.
A tag you untick no longer votes, even if the tags file still has it
(TALLY only adds there). A copy of a library picture does not vote: the
library's own does already. Several pictures accepted at once each keep
what was ticked for them; only then do they vote.

These voters live as long as the folder is open; opening it again brings
back the ones reviewed earlier, from the review kept for it. B.LAIR_QT's
library is not touched by this, what each tag looks like is not learnt again, and **How good the guesses are** still
measures the library alone.

## How good the guesses are

TALLY takes up to 1000 tagged pictures of the library (the same ones each
time), guesses each one's tags without itself, and compares the guesses at
**Show from** with the tags it really has:

- **right**: of the tags shown, the share it really has (precision);
- **found**: of its real tags, the share shown (recall);
- **tags per picture**: how many are shown.

The real tags are incomplete (nobody tags everything), so "right" is a lower
bound: some "wrong" tags are true but missing.

On the author's small library (234 pictures):

| | at 35%: right / found | at 55%: right / found |
|---|---|---|
| neighbours alone | 55% / 30% | 75% / 21% |
| with each tag's look | 63% / 32% | 75% / 23% |

A bigger library does better. Tags many pictures share come out well. Rare
ones do not: of the tags on 2 to 4 pictures, one in twelve is found, and one
that a single picture has cannot be. For those, WD14 finds more.

**Tag by tag…** next to the numbers lists them for each tag, the ones most
often wrong first. **Never suggest** adds the selected tags to the patterns in
the settings.

## WD14

SmilingWolf's `wd-vit-tagger-v3` (Apache-2.0), trained on Danbooru, gives
probabilities for about 8,100 general tags, 2,750 characters and 4 ratings;
TALLY keeps the general and character tags of at least 10%, not the ratings.

Its input is prepared as the model's demo describes: transparency over white,
padded to a white square, scaled to 448×448, BGR, values 0–255, channels last.
On real pictures its probabilities match the demo's Python pipeline within
about ±0.05 (the scaling differs). The tags are kept per picture, like CLIP's
vectors.

Mixed with the library's guesses: a tag both give is at the higher of its two
confidences, and the window shows both. A character tag from WD14 counts only
from 85% (a setting). For a duplicate only the library's tags count.

With the add-on on, TALLY also measures it: on up to 60 tagged pictures of the
library, the library's guesses alone, WD14's alone, and both together. On the
author's library at 35%: library 56% right / 32% found, WD14 55% / 44%,
together 51% / 55%.

## The tags files

B.LAIR_QT keeps a picture's tags in a hidden file next to it,
`.<file name>.txt`, tags separated by spaces, UTF-8. Its downloads write one;
its local import reads it. TALLY writes the same: what the file holds stays,
in its order, and the new tags follow without repeats. Each file is written
whole to a temporary file and then put in place, so a crash leaves the old
file or the new one, never half of one.

## Moving and copying

- **On the same filesystem** a move is a rename.
- **On another filesystem** the picture is copied, the copy's MD5 compared with
  the original's, and only then the original sent to the trash
  (`QFile::moveToTrash`, the freedesktop trash). If the trash refuses, the
  original stays and TALLY says so.
- **Names** are B.LAIR_QT's: `name.png`, else `name (2).png`… A name whose tags
  file alone is there is taken too.
- **The very same file** (same name, same MD5) in the folder already gets the
  tags; no second copy is made.
- The cache follows the files: vectors and WD14's tags move or are copied with
  them.

## What TALLY keeps

`~/.cache/tally/tally.sqlite3`:

| table | |
|---|---|
| `vectors` | path, model, size, modification time, MD5, the vector |
| `wd14` | path, model, size, modification time, its tags with probabilities |
| `review` | path, status (unseen, done, written, skipped, copied), accepted and rejected tags |

Settings are in `~/.config/tally/tally.conf`; the models in
`~/.local/share/tally/models/`. B.LAIR_QT's database is read read-only
(SQLite's `SQLITE_OPEN_READONLY`); it is written only as below.

## Into B.LAIR_QT's library

With **Also add them to B.LAIR_QT's library** ticked when moving into its
folder, TALLY writes what B.LAIR_QT's own import writes for a file inside its
folder, and nothing else:

- a row of `posts`: source `Local`, the file's MD5 as its id, its absolute
  path, its size in pixels, the tags of its tags file, the time; the columns
  of a site (URLs, rating, source page) empty, the score 0;
- a row of `post_tags` for each tag.

A file with a row already (by its path, as B.LAIR_QT's `hasFile()` matches
it) gets only the tags it lacks, without regard to case; a file whose MD5 is
that of a `Local` row whose file is still there is skipped, as B.LAIR_QT's
import skips it. Each picture is one transaction. TALLY writes only to
B.LAIR_QT's schema 2 (its `PRAGMA user_version`), never makes a database, and
waits up to 10 s for a running B.LAIR_QT to finish its own writing.
