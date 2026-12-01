[![License](https://img.shields.io/badge/License-MIT-blue.svg)](https://opensource.org/licenses/MIT)

# TrueYZ

TrueYZ is a Yaz0 compression library for C/C++ that reproduces the output of Nintendo's in-house Yaz0 encoder **byte for byte**.

## Overview

Yaz0 (also known as SZS) is a compression format commonly used in Nintendo games, including titles for the Nintendo 64, GameCube, Wii, 3DS, Wii U, and Nintendo Switch. Any conforming encoder produces a file that a Yaz0 decoder will accept, but different encoders make different parsing choices and therefore produce different bytes for the same input.

TrueYZ makes the same choices as the encoder Nintendo EAD/EPD have used since the 3DS era. Recompressing an unmodified game archive reproduces the original file exactly, so a rebuilt asset diffs cleanly against the one that shipped.

That matters when rebuilt archives must be diffable against originals to prove only the intended asset changed.

The focus of TrueYZ is **exactness**, not speed. It is not slow, but if you only need fast Yaz0 and do not care which bytes come out, use [FastYZ](https://github.com/aboood40091/FastYZ), which is roughly 18x faster on the same data.

TrueYZ is an encoder only. FastYZ provides `yaz0_decompress()` and the two libraries are designed to link side by side.

## Yaz0 Format

Yaz0 is a simple LZ77-based compression format with the following characteristics:

- **16-byte header**: Magic "Yaz0" + decompressed size (big-endian) + reserved bytes
- **Flag-byte encoding**: Each flag byte controls 8 subsequent items
  - Bit = 1: Literal byte follows
  - Bit = 0: Match reference follows (2-3 bytes)
- **Match parameters**:
  - Distance: 1-4096 bytes (12-bit encoding)
  - Length: 3-273 bytes (short form: 3-17, long form: 18-273)

### Header Structure

```
Offset  Size  Description
0x00    4     Magic signature "Yaz0" (0x59617A30)
0x04    4     Decompressed size (big-endian)
0x08    4     Reserved (alignment hint, usually 0)
0x0C    4     Reserved (usually 0)
```

### Match Encoding

**Short form (2 bytes)** for lengths 3-17:
```
Byte 0: [NNNN RRRR]  N = length - 2 (1-15), R = distance high bits
Byte 1: [RRRR RRRR]  R = distance low bits
```

**Long form (3 bytes)** for lengths 18-273:
```
Byte 0: [0000 RRRR]  R = distance high bits (length nibble = 0)
Byte 1: [RRRR RRRR]  R = distance low bits
Byte 2: [NNNN NNNN]  N = length - 18
```

## Algorithm Details

TrueYZ is a reconstruction of a zlib-derived deflate front end driving a Yaz0 token writer instead of a Huffman coder:

1. **Hash chains**: Each 3-byte sequence is hashed into a 15-bit table with zlib's rolling multiply-free hash. `head[]` holds the most recent position for a hash and `prev[]` chains older ones, exactly as `deflate.c` does.

2. **Longest match**: The chain is walked backwards for up to 4096 candidates, with zlib's `good_match` and `nice_match` early exits. Candidates are compared 4/8 bytes at a time on 32/64-bit targets using a count-trailing/leading-zeros intrinsic.

3. **Lazy matching**: A match found at one position is held back until the next position has been searched, so a longer match starting one byte later can displace it. This is the main source of the ratio advantage over a greedy parser.

4. **Sliding-window emulation**: zlib tracks positions inside a 2x window buffer that slides, not absolute file offsets. Where the search is allowed to reach depends on that offset, so the slide schedule is reproduced explicitly rather than working in absolute positions. That includes the end of the input, where zlib slides one position earlier than it does mid-stream.

Several constants deviate from stock zlib, and each deviation changes the output. They are documented at the point of use in `trueyz.c` and must not be "corrected":

| Constant | TrueYZ | Stock zlib |
|---|---|---|
| `MAX_DIST` | `4096` (full window) | `WSIZE - MIN_LOOKAHEAD` |
| `MAX_MATCH` | `273` (Yaz0 long form) | `258` (deflate length codes) |
| `MAX_LAZY` | `32` (zlib at level 7) | `258` (level 9) |

## Configuration

All options are compile-time defines.

| Define | Default | Effect |
|---|---|---|
| `TRUEYZ_STATE` | `TRUEYZ_STATE_STATIC` | Match-finder state placement. See below. |
| `TRUEYZ_LITTLE_ENDIAN` | auto-detected | Override endianness detection. Must be `0` or `1`. |

If endianness cannot be detected for your target, the build fails rather than silently guessing. Define `TRUEYZ_LITTLE_ENDIAN` yourself in that case.

The hash table geometry is deliberately **not** configurable. Changing it changes which matches are found, and the output stops being byte-exact.

### State placement and thread safety

The match finder needs 144 KiB of tables. Where they live is a trade-off between speed and reentrancy, so it is your choice:

**`TRUEYZ_STATE_STATIC` (default)**: the tables are a single static array.

- Exports `trueyz_compress()` & `trueyz_compress_align()`
- Faster on small inputs, no allocation, no per-call setup
- Costs 144 KiB of BSS
- **Not thread-safe,** concurrent compressions share one set of tables, single-threaded use only

**`TRUEYZ_STATE_SCRATCH`**: the tables live in caller-supplied scratch memory.

- Exports `trueyz_compress_scratch()` & `trueyz_compress_align_scratch()` instead
- Thread-safe, no allocation, no static footprint
- Caller-supplied scratch memory must be at least `TRUEYZ_SCRATCH_SIZE` bytes big
- Clears the hash table on every call, which costs about 2x on inputs of roughly 1 KiB (negligible by 16 KiB)

## Usage

TrueYZ consists of just two files: `trueyz.h` and `trueyz.c`. Add them to your project to use the library.

### API Reference

```c
#include "trueyz.h"

/* Compress data to a byte-exact Yaz0 stream.
   Default build (TRUEYZ_STATE_STATIC); not thread-safe. */
int trueyz_compress(const void* input, int length, void* output);
int trueyz_compress_align(const void* input, int length, void* output, int alignment);

/* Compress data to a byte-exact Yaz0 stream, thread-safe.
   Only present when built with -DTRUEYZ_STATE=TRUEYZ_STATE_SCRATCH.
   'scratch' must be at least TRUEYZ_SCRATCH_SIZE bytes and
   aligned to at least alignof(uint32_t). */
int trueyz_compress_scratch(const void* input, int length, void* output, void* scratch);
int trueyz_compress_align_scratch(const void* input, int length, void* output, int alignment, void* scratch);

/* Calculate worst-case compressed size */
#define TRUEYZ_BOUND(length) (YAZ0_HEADER_SIZE + (length) + ((length) / 8) + 1)

/* Scratch buffer size, only defined under TRUEYZ_STATE_SCRATCH */
#define TRUEYZ_SCRATCH_SIZE \
    ((size_t)((1u << TRUEYZ_HASH_LOG) + TRUEYZ_WINDOW_SIZE + 1) * sizeof(uint32_t))
```

Both compression functions return `0` on failure.

### Example: Compression

```c
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "trueyz.h"

int main(void) {
    /* Your input data */
    const char* data = "Hello, Yaz0 compression!";
    int data_len = strlen(data) + 1;

    /* Allocate output buffer */
    int max_compressed = TRUEYZ_BOUND(data_len);
    uint8_t* compressed = malloc(max_compressed);

    /* Compress */
    int compressed_size = trueyz_compress(data, data_len, compressed);

    printf("Original: %d bytes\n", data_len);
    printf("Compressed: %d bytes\n", compressed_size);

    /* Write to file, etc. */

    free(compressed);
    return 0;
}
```

### Example: Compression from multiple threads

```c
/* Build with -DTRUEYZ_STATE=TRUEYZ_STATE_SCRATCH */
#include <stdlib.h>
#include "trueyz.h"

void* worker(void* arg) {
    /* One scratch buffer per thread; it may be reused across calls
       and does not need to be initialized. */
    void* scratch = malloc(TRUEYZ_SCRATCH_SIZE);

    for (...) {
        int n = trueyz_compress_scratch(input, length, output, scratch);
        ...
    }

    free(scratch);
    return NULL;
}
```

### Example: Verifying a file rebuilds exactly

```c
/* Use FastYZ for the decompressor. */
#include "trueyz.h"
#include "fastyz.h"

int rebuilds_exactly(const uint8_t* szs, int szs_len) {
    if (szs_len < YAZ0_HEADER_SIZE || !yaz0_is_valid(szs))
        return 0;

    uint32_t raw_len = yaz0_get_decompressed_size(szs);
    uint8_t* raw = malloc(raw_len);
    if (yaz0_decompress(szs, szs_len, raw, raw_len) != (int)raw_len) {
        free(raw);
        return 0;
    }

    uint8_t* rebuilt = malloc(TRUEYZ_BOUND(raw_len));
    int rebuilt_len = trueyz_compress(raw, (int)raw_len, rebuilt);

    int ok = (rebuilt_len == szs_len) && !memcmp(rebuilt, szs, szs_len);

    free(rebuilt);
    free(raw);
    return ok;
}
```

## Performance

Measured on 40 representative *New Super Mario Bros. U* archives, 499.4 MiB of payload, ranging from 41 KiB to 67 MiB, single-threaded, Release build:

| | Ratio | Throughput |
|---|---|---|
| TrueYZ | 26.66% | 32 MB/s |
| FastYZ | 35.82% | 572 MB/s |

## Portability

TrueYZ is C99 and builds on both little-endian and big-endian targets. Compressed output is **byte-identical regardless of host endianness**, so an asset pipeline produces the same artifact on any build machine.

Verified on x86-64, AArch64, 32-bit big-endian PowerPC and 64-bit big-endian PowerPC.

## Building

The library itself needs no build system; simply drop `trueyz.c` and `trueyz.h` into your project.

The CLI tool uses [premake5](https://premake.github.io/):

1. Invoke Premake on your system as:  
    * GCC: `premake5 gmake`
    * Clang: `premake5 --cc=clang gmake`
    * MSBuild+Clang-cl: `premake5 vs2022`
2. Compile:
    * GCC and Clang: Using `make` with `-C build config={Config}_{Architecture}` (e.g., `make -C build config=Release_x64`).
    * For MSBuild+Clang-cl: Using the command `msbuild TrueYZ.sln /m /p:Configuration={Config} /p:Platform={Architecture} /p:PlatformToolset=ClangCl` (e.g., `msbuild TrueYZ.sln /m /p:Configuration=Release /p:Platform=x64 /p:PlatformToolset=ClangCl`).

The output executable will be in `bin/Release/x64` for the given example commands.

## Command-Line Tool

TrueYZ includes a simple CLI tool for compressing files.

### Usage

```bash
# Compress a file (auto-generates output name)
trueyz file.bin              # Creates file.bin.yaz0

# Compress with custom output name
trueyz file.bin -o output.szs

# Compress with an alignment hint of 32
trueyz -a 32 input.bin

# Overwrite an existing output file
trueyz -f file.bin

# Show help
trueyz --help
```

### Options

| Option | Description |
|--------|-------------|
| `-o <file>` | Specify output filename |
| `-a <n>` | Store an alignment hint of <n> in the Yaz0 header |
| `-f, --force` | Overwrite the output file if it already exists |
| `-h, --help` | Show help message |
| `-v, --version` | Show version information |

The tool will not overwrite an existing file unless `-f` is given, and refuses to write its output over its own input. It exits `0` on success and `1` on any failure, and removes a partially written output file if the write fails.

## Changes since v1.0.0

**Exactness**

- Fixed the window slide at the end of the input. zlib slides its window one position earlier there than it does mid-stream, and v1.0.0 slid at the mid-stream position throughout, so one search near the end of the input could reach further back than the reference encoder's.  
  Only inputs of at least 7916 bytes whose length modulo 4096 is 3820 or more can be affected, and only at a single position within their last 276 bytes. Output for every other input is unchanged.
- `MIN_LOOKAHEAD` now matches stock zlib (`MAX_MATCH + MIN_MATCH + 1`). v1.0.0 dropped the `+ 1` to obtain the mid-stream slide position, which `window_position()` now derives from the real constant.

**API**

- `trueyz_compress_align` and `trueyz_compress_align_scratch` now fail on an alignment of zero, as documented. They previously accepted it and wrote the same header as `trueyz_compress`.

**Build**

- Fixed a GCC `-Wold-style-declaration` warning on `compress_static`.

## Acknowledgements

The match finder is a reconstruction of the strategy in [zlib](https://github.com/madler/zlib) by Jean-loup Gailly and Mark Adler. The shared portability shims and the Yaz0 token layout follow [FastYZ](https://github.com/aboood40091/FastYZ).
