#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const char *input_file;
    int have_before;
    int have_after;
    uint16_t before_from, before_to;
    uint16_t after_from, after_to;
} Options;

static int parse_hex_address_range(const char *input_text, uint16_t *from, uint16_t *to)
{
    char *end;
    unsigned long first, last;

    /* try to parse first hex address */
    errno = 0;
    first = strtoul(input_text, &end, 16);
    if (errno != 0 || end == input_text || *end != ':') {
        fprintf(stderr, "unable to parse start address from given range: %s\n", input_text);
        return 0;
    }

    /* try to parse second hex address */
    const char *second_text = end + 1;
    errno = 0;
    last = strtoul(second_text, &end, 16);
    if (errno || end == second_text || *end != '\0') {
        fprintf(stderr, "unable to parse end address from given range: %s\n", input_text);
        return 0;
    }

    /* check range */
    if (first > 0xFFFF || last > 0xFFFF || first > last) {
        fprintf(stderr, "start address is larger that end address\n");
        return 0;
    }

    *from = (uint16_t)first;
    *to = (uint16_t)last;
    return 1;
}

static void display_usage(const char *program)
{
    fprintf(stderr,
        "Usage: %s name_of_xex_file "
        "[--mem-dump-before from:to] "
        "[--mem-dump-after from:to]\n"
        "Addresses are hexadecimal 16-bit values; for example, 1000:1FFF.\n",
        program);
}

int parse_cli_options(int argc, char *argv[], Options *opts)
{
    for (int i = 1; i < argc; ) {
        if (strcmp(argv[i], "--mem-dump-before") == 0 ||
            strcmp(argv[i], "--mem-dump-after") == 0) {

            int is_before = strcmp(argv[i], "--mem-dump-before") == 0;
            if (i + 1 >= argc) {
                fprintf(stderr, "Missing address range after %s\n", argv[i]);
                display_usage(argv[0]);
                return EXIT_FAILURE;
            }

            uint16_t from, to;
            if (!parse_hex_address_range(argv[i + 1], &from, &to)) {
                fprintf(stderr, "Invalid address range: %s\n", argv[i + 1]);
                display_usage(argv[0]);
                return EXIT_FAILURE;
            }

            if (is_before) {
                if (opts->have_before) {
                    fprintf(stderr, "--mem-dump-before specified more than once\n");
                    return EXIT_FAILURE;
                }
                opts->have_before = 1;
                opts->before_from = from;
                opts->before_to = to;
            } else {
                if (opts->have_after) {
                    fprintf(stderr, "--mem-dump-after specified more than once\n");
                    return EXIT_FAILURE;
                }
                opts->have_after = 1;
                opts->after_from = from;
                opts->after_to = to;
            }

            i += 2;
        } else if (argv[i][0] == '-') {
            fprintf(stderr, "Unknown option: %s\n", argv[i]);
            display_usage(argv[0]);
            return EXIT_FAILURE;
        } else {
            if (opts->input_file) {
                fprintf(stderr, "Unexpected extra argument: %s\n", argv[i]);
                display_usage(argv[0]);
                return EXIT_FAILURE;
            }
            opts->input_file = argv[i++];
        }
    }

    if (!opts->input_file) {
        display_usage(argv[0]);
        return EXIT_FAILURE;
    }
    return 0;
}

int main(int argc, char *argv[])
{
    Options opts = {0};
    parse_cli_options(argc, argv, &opts);

    /* use opts.input_file and the requested ranges here. */
    printf("Input: %s\n", opts.input_file);
    if (opts.have_before)
        printf("Dump before: %04X:%04X\n",
               opts.before_from, opts.before_to);
    if (opts.have_after)
        printf("Dump after:  %04X:%04X\n",
               opts.after_from, opts.after_to);

    return EXIT_SUCCESS;
}
