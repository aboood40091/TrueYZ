/*
  TrueYZ Command-Line Interface

  A simple command-line tool for compressing files using the Yaz0
  compression format.

  Usage:
    trueyz [-a alignment] [-o output] input
    trueyz input.bin                     # Compress to input.bin.yaz0
    trueyz input.bin -o output.szs       # Compress to output.szs
    trueyz -a 32 input.bin               # Compress with an alignment hint of 32
*/

#include "trueyz.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* ========================================================================
 * Constants
 * ======================================================================== */

#define PROGRAM_NAME    "trueyz"
#define PROGRAM_VERSION TRUEYZ_VERSION_STRING

/* ========================================================================
 * File I/O Utilities
 * ======================================================================== */

/*
 * Read entire file into memory.
 * Returns allocated buffer (caller must free) or NULL on error.
 */
static uint8_t* read_file(const char* filename, long* out_size)
{
    FILE* fp = fopen(filename, "rb");
    if (!fp) {
        fprintf(stderr, "Error: Cannot open '%s' for reading\n", filename);
        return NULL;
    }

    fseek(fp, 0, SEEK_END);
    long size = ftell(fp);
    fseek(fp, 0, SEEK_SET);

    if (size <= 0) {
        fprintf(stderr, "Error: File '%s' is empty or invalid\n", filename);
        fclose(fp);
        return NULL;
    }

    uint8_t* buffer = (uint8_t*)malloc(size);
    if (!buffer) {
        fprintf(stderr, "Error: Failed to allocate %ld bytes\n", size);
        fclose(fp);
        return NULL;
    }

    size_t read = fread(buffer, 1, size, fp);
    fclose(fp);

    if ((long)read != size) {
        fprintf(stderr, "Error: Failed to read '%s' (expected %ld, got %zu)\n",
                filename, size, read);
        free(buffer);
        return NULL;
    }

    *out_size = size;
    return buffer;
}

/*
 * Write buffer to file.
 * Returns 0 on success, -1 on error.
 */
static int write_file(const char* filename, const uint8_t* data, size_t size)
{
    FILE* fp = fopen(filename, "wb");
    if (!fp) {
        fprintf(stderr, "Error: Cannot open '%s' for writing\n", filename);
        return -1;
    }

    size_t written = fwrite(data, 1, size, fp);

    int flush_failed = (fflush(fp) != 0);
    int close_failed = (fclose(fp) != 0);

    if (written != size || flush_failed || close_failed) {
        fprintf(stderr, "Error: Failed to write '%s' (expected %zu, wrote %zu)\n",
                filename, size, written);

        /* don't leave a truncated file behind */
        remove(filename);

        return -1;
    }

    return 0;
}

static int g_force = 0;

/*
 * Refuse to destroy an existing file unless -f was given.
 */
static int check_output_ok(const char* input, const char* output)
{
    FILE* fp;

    if (strcmp(input, output) == 0) {
        fprintf(stderr, "Error: Output '%s' is the same as the input\n", output);
        return 0;
    }

    if (g_force)
        return 1;

    fp = fopen(output, "rb");
    if (fp) {
        fclose(fp);
        fprintf(stderr, "Error: '%s' already exists (use -f to overwrite)\n", output);
        return 0;
    }

    return 1;
}


/* ========================================================================
 * String Utilities
 * ======================================================================== */

/*
 * Generate output filename based on the input filename.
 */
static char* generate_output_filename(const char* input)
{
    size_t len = strlen(input);
    char* output;

    /* Append .yaz0 extension */
    output = (char*)malloc(len + 5 + 1);
    if (output) {
        strcpy(output, input);
        strcat(output, ".yaz0");
    }

    return output;
}

/* ========================================================================
 * Compression Operations
 * ======================================================================== */

static int do_compress(const char* input_file, const char* output_file, int alignment)
{
    long input_size;
    uint8_t* input_data = read_file(input_file, &input_size);
    if (!input_data)
        return 1;

    if (input_size > 0x7FFFFFF0L) {
        fprintf(stderr, "Error: '%s' is too large (max ~2 GiB)\n", input_file);
        free(input_data);
        return 1;
    }

    /* Allocate output buffer with worst-case size */
    size_t max_output = TRUEYZ_BOUND((size_t)input_size);
    uint8_t* output_data = (uint8_t*)malloc(max_output);
    if (!output_data) {
        fprintf(stderr, "Error: Failed to allocate output buffer\n");
        free(input_data);
        return 1;
    }

    /* Compress */
    int output_size;
#if TRUEYZ_STATE == TRUEYZ_STATE_SCRATCH
    void* scratch = malloc(TRUEYZ_SCRATCH_SIZE);
    clock_t start = clock();
    if (alignment > 0) {
        output_size = trueyz_compress_align_scratch(input_data, (int)input_size, output_data, alignment, scratch);
    } else {
        output_size = trueyz_compress_scratch(input_data, (int)input_size, output_data, scratch);
    }
    clock_t end = clock();
    free(scratch);
#else
    clock_t start = clock();
    if (alignment > 0) {
        output_size = trueyz_compress_align(input_data, (int)input_size, output_data, alignment);
    } else {
        output_size = trueyz_compress(input_data, (int)input_size, output_data);
    }
    clock_t end = clock();
#endif

    if (output_size <= 0) {
        fprintf(stderr, "Error: Compression failed\n");
        free(input_data);
        free(output_data);
        return 1;
    }

    /* Write output */
    int result = write_file(output_file, output_data, output_size);

    if (result == 0) {
        double elapsed = (double)(end - start) / CLOCKS_PER_SEC;
        double ratio = 100.0 * output_size / input_size;

        printf("Compressed: %s -> %s\n", input_file, output_file);
        printf("  Original:   %ld bytes\n", input_size);
        printf("  Compressed: %d bytes (%.1f%%)\n", output_size, ratio);
        if (alignment > 0)
            printf("  Alignment:  %d\n", alignment);
        if (elapsed > 0.0) {
            double speed = (input_size / (1024.0 * 1024.0)) / elapsed;
            printf("  Time:       %.3f sec (%.1f MB/s)\n", elapsed, speed);
        } else {
            printf("  Time:       < 1 tick\n");
        }
    }

    free(input_data);
    free(output_data);
    return result;
}

/* ========================================================================
 * Usage and Main
 * ======================================================================== */

static void print_usage(void)
{
    printf("TrueYZ v%s - Byte-exact Yaz0 compression\n", PROGRAM_VERSION);
    printf("\n");
    printf("Usage: %s [options] <input>\n", PROGRAM_NAME);
    printf("\n");
    printf("Options:\n");
    printf("  -o <file>     Specify output filename\n");
    printf("  -a <n>        Store an alignment hint of <n> in the Yaz0 header\n");
    printf("  -f, --force   Overwrite the output file if it already exists\n");
    printf("  -h, --help    Show this help message\n");
    printf("  -v, --version Show version information\n");
    printf("\n");
    printf("The alignment hint must be greater than zero, and is only specified\n");
    printf("by relatively new games. Omit it unless the target game expects one.\n");
    printf("\n");
    printf("Examples:\n");
    printf("  %s file.bin                 Compress to file.bin.yaz0\n", PROGRAM_NAME);
    printf("  %s file.bin -o out.szs      Compress to out.szs\n", PROGRAM_NAME);
    printf("  %s -a 32 file.bin           Compress with an alignment hint of 32\n", PROGRAM_NAME);
}

static void print_version(void)
{
    printf("TrueYZ v%s\n", PROGRAM_VERSION);
    printf("Byte-exact Yaz0 compression\n");
    printf("https://github.com/aboood40091/TrueYZ\n");
}

int main(int argc, char* argv[])
{
    const char* input_file = NULL;
    const char* output_file = NULL;
    char* generated_output = NULL;
    int alignment = 0;

    /* Parse command-line arguments */
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-f") == 0 || strcmp(argv[i], "--force") == 0) {
            g_force = 1;
        } else if (strcmp(argv[i], "-o") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "Error: -o requires an argument\n");
                return 1;
            }
            output_file = argv[++i];
        } else if (strcmp(argv[i], "-a") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "Error: -a requires an argument\n");
                return 1;
            }

            char* parse_end;
            long value = strtol(argv[++i], &parse_end, 0);

            if (*parse_end != '\0' || value <= 0 || value > 0x7FFFFFFFL) {
                fprintf(stderr, "Error: Invalid alignment '%s' (must be greater than zero)\n", argv[i]);
                return 1;
            }

            alignment = (int)value;
        } else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            print_usage();
            return 0;
        } else if (strcmp(argv[i], "-v") == 0 || strcmp(argv[i], "--version") == 0) {
            print_version();
            return 0;
        } else if (argv[i][0] == '-') {
            fprintf(stderr, "Error: Unknown option '%s'\n", argv[i]);
            return 1;
        } else {
            if (input_file) {
                fprintf(stderr, "Error: Multiple input files specified\n");
                return 1;
            }
            input_file = argv[i];
        }
    }

    /* Validate arguments */
    if (!input_file) {
        fprintf(stderr, "Error: No input file specified\n");
        fprintf(stderr, "Use '%s --help' for usage information\n", PROGRAM_NAME);
        return 1;
    }

    /* Generate output filename if not specified */
    if (!output_file) {
        generated_output = generate_output_filename(input_file);
        if (!generated_output) {
            fprintf(stderr, "Error: Failed to generate output filename\n");
            return 1;
        }
        output_file = generated_output;
    }

    if (!check_output_ok(input_file, output_file)) {
        free(generated_output);
        return 1;
    }

    int result = do_compress(input_file, output_file, alignment);

    free(generated_output);
    return result != 0 ? 1 : 0;
}
