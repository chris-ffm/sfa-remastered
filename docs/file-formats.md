# File formats of Starfleet Academy

Worked out from the files and the executable. All numbers are **big-endian** unless noted. The readers live in `src/formats`, `src/data`, `src/script` and `src/setup`; the header of each file has the details.

| Files | Content | Reader |
|---|---|---|
| `data.dat`, `MUSIC.DAT`, `INSTALL.DAT` | Interplay container | `src/setup/archive.cpp`, `tools/sfa_dat.py` |
| `*.INT` | mission and menu scripts | `src/script/int_file.cpp`, `vm.cpp` |
| `*.PCX`, `*.PAL` | pictures (8 bit), palettes | `src/formats/image.cpp` |
| `*.FLC` | Autodesk animation, little-endian | `src/formats/flc.cpp` |
| `*.MVE` | Interplay film, 8 bit with palette | `src/formats/mve.cpp` |
| `*.ACM` | Interplay sound, with an `SFAD` header | `src/formats/acm.cpp` |
| `*.FON`, `*.AAF` | bitmap font, antialiased font | `src/formats/font.cpp` |
| `*.LWO`, `*.LWS` | LightWave object (`LWOB`), LightWave scene (text) | `src/formats/lwo.cpp`, `lws.cpp` |
| `*.SHP` | ship description (text) | `src/data/shipdef.cpp` |
| `*.DMG` | hit zones of a ship (text) | `src/data/damage_areas.cpp` |
| `*.SYS` | star system, IFF `FORM SFAS` | `src/data/starsystem.cpp` |
| `*.SDB` | string table `SDBA`, one file per language | `src/data/stringdb.cpp` |
| `*.SDF` | layout of a screen (text) | `src/data/screendef.cpp` |

Scripts name pictures `.gfx`; the file on disk is a `.PCX`.

## Container

1. Header: u32 number of directories, u32 (unknown), u32 0, u32 stamp.
2. One Pascal string per directory (path, `.` = root).
3. One block per directory: u32 number of files, u32 (unknown), u32 0x10, u32 stamp. Per file: Pascal string name, u32 flags, u32 offset, u32 size, u32 packed size.

| Flag | Data |
|---|---|
| `0x20` | uncompressed at the offset, packed size 0 |
| `0x40` | blocks of u16 length and data, each up to 16384 bytes of output |

Blocks are compressed with LZSS (Okumura: N = 4096, F = 18, threshold 2, flag bits from the lowest, 1 = literal, ring buffer filled with blanks, starting at 4078). The ring starts anew with every block. If bit 15 of the length is set, the block is uncompressed and the lower 15 bits are its length.

`data.dat` of CD 1 holds 6361 files, 87 MB unpacked.

## Scripts (`*.INT`)

| Offset | Content |
|---|---|
| `0x00` | start code, 0x2a bytes, with the return points for calls from outside |
| `0x2a` | u32 number of procedures *n* |
| `0x2e` | *n* × 24 bytes: `+0` offset of the name, `+4` flags (4 = external, 0x10 = atomic), `+0x10` start address (0 = variable without code), `+0x14` number of arguments |
| *o* = `0x2e` + 24 *n* | u32 size, then the names |
| *o* + 4 + size | static strings, each preceded by u16 length and u16 reference count |
| after that | code up to the end of the file |

**Instructions** are 16 bit words with bit 15 set; the lower 10 bits are the opcode. Only opcode 1 (push) is followed by a 4 byte value, all other operands come from the stack. The bits 14 to 11 of a push give the type:

| Word | Type |
|---|---|
| `0xC001` | integer |
| `0xA001` | float |
| `0x9001` | static string |
| `0x9801` | dynamic string |

There are 395 opcodes: 76 for the core of the language, 83 for the library, 236 for the game. `src/script/opcode_table.inc` lists them with the number of arguments and results.

**Execution:** a value stack with cells of 6 bytes (value and type) and a second stack for return addresses and frames. Arguments are pushed in source order. Comparisons test the top element against the one below it. Scripts run cooperatively, 10 instructions per script and round; procedures marked as atomic run without interruption. Timed calls (`call_delayed`, in seconds) and conditional calls (`call_if`) are marks in the procedure table that are checked after every round.
