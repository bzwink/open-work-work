# Reader for a Reforged Install

`common/casc.c` reads single files out of a local Warcraft III: Reforged install. That game keeps its files in CASC
storage and no longer in MPQ archives. Nothing in the engine calls the reader yet. It is the first part of an optional
use of Reforged's art, off by default, for players who own both games. The second is the
[format of its models](../games/warcraft-3/reforged-models.md).

It is written for this project and uses zlib alone. It is not CascLib, which the
[project decisions](../project-decisions.md#scope) rule out.

## What it does and does not do

- It only reads. No file of the install is written, cached, copied or downloaded.
- A file the install has not downloaded, or an encrypted one, is absent: `Casc_Read` returns NULL.
- It reads the install that is there and knows nothing of Blizzard's servers.

## From a name to its bytes

| Step | File of the install | Code |
|---|---|---|
| The active build's key | `.build.info`, column `Build Key` of the row with `Active` 1 | `Casc_BuildKey` |
| The keys of the path tables | `Data/config/ab/cd/abcd…`, lines `vfs-root` and `vfs-N` | `Casc_ReadConfig` |
| Where each key lies | The newest `Data/data/BBVVVVVVVV.idx` of each of 16 buckets (bucket and version in hex) | `Casc_ReadIndices` |
| Names to keys | The path tables (`TVFS`), read through the steps below; a table can hold others | `Casc_ReadTable` |
| The bytes | `Data/data/data.NNN`, a 30-byte head, then a `BLTE` container of plain (`N`) and zlib (`Z`) chunks | `Casc_Unpack` |

A name is the storage's own: `war3.w3mod:units/unitdata.slk`, with a colon where one path table opens another. Case and
the kind of slash do not matter. A large file has several keys, one for each part.

Only the first 9 bytes of a key are kept, as in the indices. Names are kept as 64-bit hashes. An install of 175,346
files opened in 0.1 seconds on an M2 Max (January 2027).

Sizes and places come from files that can be damaged. Each is checked against its own file, by subtraction, since a sum
of two such numbers can wrap (`Casc_Inside`).

## Tests

`casc.*` in the commands suite writes a small storage of its own under `build/tests/casc` and needs no install:

```sh
python3 tools/oww.py test commands 'casc.*'
```
