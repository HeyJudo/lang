#include "epsilon/console.h"
#include "epsilon/parser.h"
#include <stdio.h>

int main(int argc, char *argv[]) {
    int rc;
    if (argc < 2) {
        printf("Usage: %s \"Symbol Table.txt\"\n", argv[0]);
        return 1;
    }
    epsilon_console_use_utf8();
    rc = epsilon_parse_file(argv[1]);
    return rc != 0 ? 1 : 0;
}
