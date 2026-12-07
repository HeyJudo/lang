#include "epsilon/lexer.h"
#include <stdio.h>

int main(int argc, char *argv[]) {
    int rc;
    if (argc < 2) {
        fprintf(stderr, "Usage: %s <file.epl>\n", argv[0]);
        return 1;
    }
    rc = epsilon_lex_file(argv[1]);
    return rc != 0 ? 1 : 0;
}
