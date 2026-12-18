# What goes over the network

TALLY works offline. It goes online only to download a model, and only after
you say yes.

| When | What | From | Checked by |
|---|---|---|---|
| The first start, or **Learn again** with no model | the CLIP model, `clip-vit-b32-visual.onnx`, 335 MB | `github.com/Voyd0Molnar/tally/releases/download/v0.2.0/` | SHA-256 `3e276806957d6d912cb8464139550962997df1df9ece6dea0ab17e9d4bfed048` |
| **WD14 add-on → Turn on**, files missing | `model.onnx`, 379 MB, and `selected_tags.csv`, 308 kB | `huggingface.co/SmilingWolf/wd-vit-tagger-v3`, commit `7f6b584d0bd3f55c4531f14ba3d4761b2bccdc0f` | SHA-256 `35f23693…065b6` and `298633d9…41217` |

Each file is downloaded into a `.part` file, checked, and only then given its
name. A file that does not match its checksum is deleted, never used. Closing
TALLY or **Stop** in the middle leaves nothing behind.

The requests carry the user agent `TALLY` and nothing about you or your
pictures. Redirects are followed only from HTTPS to HTTPS (GitHub and Hugging
Face hand the files out from their CDNs).

Nothing else:

- no updates are looked for, no statistics are sent, no crash reports;
- your pictures, tags and library never leave the computer;
- **Support TALLY → Sure** opens `buymeacoffee.com/voyd0molnar` in your browser;
  TALLY itself sends nothing.
