/*
 * semantic_main.c - the standalone semantic program. Unlike the lexer and the
 * parser, the semantic stage needs their results, so this one runs all three
 * in order on a .epl file and stops at the first stage that finds errors.
 */
#include "epsilon/console.h"
#include "epsilon/lexer.h"
#include "epsilon/parser.h"
#include "epsilon/semantic.h"
#include <stdio.h>

#define SEMANTIC_PATH_MAX 4096

/* Usage: epsilon-semantic <file.epl>. Exit code 0 = accepted, 1 = rejected. */
int main(int argc, char *argv[]) {
    char table_path[SEMANTIC_PATH_MAX];
    char output_path[SEMANTIC_PATH_MAX];
    int lex_rc;
    int parse_rc;
    int sem_rc;

    if (argc < 2) {
        printf("Usage: %s <file.epl>\n", argv[0]);
        return 1;
    }

    epsilon_console_use_utf8();
    epsilon_remove_stale_semantic_output(argv[1]);
    lex_rc = epsilon_lex_file(argv[1]);
    if (lex_rc != 0) {
        return 1;
    }
    if (epsilon_make_symbol_table_path(argv[1], table_path, sizeof table_path) != 0) {
        fprintf(stderr, "Error: symbol table path is too long.\n");
        return 1;
    }
    parse_rc = epsilon_parse_file(table_path);
    if (parse_rc != 0) {
        return 1;
    }
    if (epsilon_make_semantic_output_path(argv[1], output_path, sizeof output_path) != 0) {
        fprintf(stderr, "Error: semantic output path is too long.\n");
        return 1;
    }
    sem_rc = epsilon_analyze_tree(epsilon_get_parse_tree(), output_path);
    return sem_rc != 0 ? 1 : 0;
}
