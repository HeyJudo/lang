/*
 * lexer_main.c - the standalone lexer program. All it does is take the file
 * name from the command line and call epsilon_lex_file().
 */
#include "epsilon/lexer.h"
#include <stdio.h>

/* Usage: epsilon-lexer <file.epl>. Exit code 0 = no errors, 1 = errors. */
int main(int argc, char *argv[]) {
    int rc;
    if (argc < 2) {
        fprintf(stderr, "Usage: %s <file.epl>\n", argv[0]);
        return 1;
    }
    rc = epsilon_lex_file(argv[1]);
    return rc != 0 ? 1 : 0;
}
