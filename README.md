
# TALLY

Tagging Assistant for Local Libraries (Yours).

Suggests tags for your pictures based on the tags already in your own library. Made as a companion to [B.LAIR_QT](https://github.com/Voyd0Molnar/Booruqt/), although it does not need it running, and changes its library only when you ask it to.

Point it at a folder, go through the suggestions, accept what fits. TALLY writes the tags next to the pictures, or puts the pictures with their tags into B.LAIR_QT's folder, ready for its import or added to its library at once. All of it runs locally on your machine.

Part of the same family as [HOARD](https://github.com/Voyd0Molnar/hoard), the board of pictures that learns your taste from the same library.

Tested on my own tagging convention, not on anyone else's. In theory it works semi-standalone: any folders with tags files can be its library, and with the WD14 add-on it needs no library at all. If you want to use it for your own setup, fork or modify it.

![Reviewing a folder](docs/screenshot-review.webp)

<img src="docs/screenshot-tags.webp" width="360" alt="Suggestions, and the similar pictures of the library behind them">

## Features

- Learns from B.LAIR_QT's library (read only) and from any folders with tags files.
- Shows how sure it is of each tag, and the pictures of your library it comes from.
- Measures how good its guesses are on your own library, tag by tag too; a tag
  not worth having can be turned off there.
- Learns from your own answers as you go: each picture you mark done helps guess the rest of the folder.
- Optional WD14 add-on: Danbooru's tags for any picture, even with no library at all.
- Writes tags files, or moves or copies the pictures with their tags into B.LAIR_QT's folder, and if you like straight into its library.
- Never overwrites tags, never deletes a picture outright.
- Keyboard first: Ctrl+Enter accepts and moves on.
- B.LAIR_QT's themes. EN, PL, DE, DA, RU, simplified Chinese, Japanese.

## Implementation

C++20/Qt6, ONNX Runtime, SQLite.

Pictures are compared with CLIP; a picture's tags are voted on by its 10 most similar pictures in your library. No external services or LLMs involved.

### CLIP

Required. OpenAI's ViT-B/32 (MIT), a one-time 335 MB download on the first start, after asking. CPU is enough.

### WD14

Optional. SmilingWolf's [wd-vit-tagger-v3](https://huggingface.co/SmilingWolf/wd-vit-tagger-v3) (Apache-2.0), a one-time 379 MB download when turned on. Suggests what your library has never seen.

## Packages

Arch, Debian 13, Ubuntu 24.04 and 26.04, Fedora 43 and 44, and Windows (a portable zip): [Releases](https://github.com/Voyd0Molnar/tally/releases).

Arch: the packages are signed, so `pacman -U` can also take a release's
address. Once per computer, trust the key they are signed with
(fingerprint `8E5BE1576DAA07CFFBE4FE66BCFC9EF7CA9E68B7`):

```bash
curl -LO https://raw.githubusercontent.com/Voyd0Molnar/tally/main/packaging/re-v0-packages.asc
sudo pacman-key --add re-v0-packages.asc
sudo pacman-key --lsign-key 8E5BE1576DAA07CFFBE4FE66BCFC9EF7CA9E68B7
```

## Build

Dependencies:

- Qt6 (base, tools, svg)
- ONNX Runtime
- CMake >= 3.21
- Ninja

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
./build/tally
```

Install:

```sh
sudo cmake --install build
```

For Arch Linux, PKGBUILD is provided.

```sh
makepkg -si
```

## Data

```
~/.local/share/tally/
~/.config/tally/
~/.cache/tally/
```

On Windows: `%LOCALAPPDATA%\tally\`, `%LOCALAPPDATA%\cache\tally\` and the registry key `HKEY_CURRENT_USER\Software\tally`.

TALLY reads B.LAIR_QT's library. It writes to it only when you tick **Also add them to B.LAIR_QT's library** while moving pictures into its folder, and then as B.LAIR_QT's own import does. Network access is used only to download CLIP and the optional WD14, after asking.

## Documentation

- [Using TALLY](docs/usage.md)
- [How it works](docs/how-it-works.md)
- [What goes over the network](docs/network.md)
- [Development](docs/development.md)

## Support

Cat name is Tail Touch.

[buymeacoffee.com/voyd0molnar](https://buymeacoffee.com/voyd0molnar)

## Licence

[MPL-2.0](LICENSE). Third-party notices, CLIP's and WD14's included: [NOTICE.md](NOTICE.md). The images, those in the screenshots included, belong to their artists.
