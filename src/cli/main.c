/*
 * main.c - the unified "epsilon" command. It does no lexing, parsing or
 * checking itself: it only reads the command (lex, parse, analyze, check,
 * run) and calls the right stage.
 */
#include "epsilon/console.h"
#include "epsilon/interpreter.h"
#include "epsilon/lexer.h"
#include "epsilon/parser.h"
#include "epsilon/semantic.h"
#include <stdio.h>
#include <string.h>

/* The version text, and the longest file path the CLI will build. */
#define EPSILON_VERSION "0.1.0"
#define EPSILON_PATH_MAX 4096

/* print_usage(): the help text. */
static void print_usage(const char *program) {
    printf("Usage: %s <command> [args]\n\n", program);
    printf("Commands:\n");
    printf("  lex <file.epl>              Run lexical analysis (writes Symbol Table.txt)\n");
    printf("  parse <Symbol Table.txt>    Run syntax analysis (writes Parse Tree.txt)\n");
    printf("  analyze <file.epl>          Run semantic analysis (writes Semantic Output.txt)\n");
    printf("  check <file.epl>            Run lex -> parse -> analyze pipeline\n");
    printf("  run <file.epl>              Check the program, then run it\n");
    printf("  --help, -h                  Show this help message\n");
    printf("  --version, -v               Show version\n");
}

/*
 * run_semantic_pipeline(): the "analyze" and "check" commands. Runs the three
 * stages in order: lex, then parse the Symbol Table the lexer wrote, then
 * analyze the tree the parser kept. If the lexer or the parser reports errors
 * the next stage is NOT run, because the tree would be wrong. Returns 0 only
 * when all three stages accepted the program.
 */
static int run_semantic_pipeline(const char *source_path) {
    char table_path[EPSILON_PATH_MAX];
    char semantic_path[EPSILON_PATH_MAX];
    int lex_rc;
    int parse_rc;
    int sem_rc;

    epsilon_remove_stale_semantic_output(source_path);
    lex_rc = epsilon_lex_file(source_path);
    if (lex_rc < 0) {
        return 1;
    }
    if (epsilon_make_symbol_table_path(source_path, table_path, sizeof table_path) != 0) {
        fprintf(stderr, "Error: symbol table path is too long.\n");
        return 1;
    }
    parse_rc = epsilon_parse_file(table_path);
    if (lex_rc != 0 || parse_rc != 0) {
        return 1;
    }
    if (epsilon_make_semantic_output_path(source_path, semantic_path, sizeof semantic_path) != 0) {
        fprintf(stderr, "Error: semantic output path is too long.\n");
        return 1;
    }
    sem_rc = epsilon_analyze_tree(epsilon_get_parse_tree(), semantic_path);
    return sem_rc == 0 ? 0 : 1;
}

/* main(): pick the command. "lex" and "parse" run one stage; "analyze" and
 * "check" run the pipeline; "run" is reserved for the interpreter (Stage 4). */
int main(int argc, char *argv[]) {
    const char *cmd;
    if (argc < 2) {
        print_usage(argv[0]);
        return 1;
    }

    epsilon_console_use_utf8();
    cmd = argv[1];
    if (strcmp(cmd, "--help") == 0 || strcmp(cmd, "-h") == 0) {
        print_usage(argv[0]);
        return 0;
    }
    if (strcmp(cmd, "--version") == 0 || strcmp(cmd, "-v") == 0) {
        printf("epsilon %s\n", EPSILON_VERSION);
        return 0;
    }
    if (strcmp(cmd, "lex") == 0) {
        if (argc < 3) {
            fprintf(stderr, "Usage: %s lex <file.epl>\n", argv[0]);
            return 1;
        }
        return epsilon_lex_file(argv[2]) != 0 ? 1 : 0;
    }
    if (strcmp(cmd, "parse") == 0) {
        if (argc < 3) {
            fprintf(stderr, "Usage: %s parse \"Symbol Table.txt\"\n", argv[0]);
            return 1;
        }
        return epsilon_parse_file(argv[2]) != 0 ? 1 : 0;
    }
    if (strcmp(cmd, "check") == 0) {
        if (argc < 3) {
            fprintf(stderr, "Usage: %s check <file.epl>\n", argv[0]);
            return 1;
        }
        return run_semantic_pipeline(argv[2]);
    }
    if (strcmp(cmd, "analyze") == 0) {
        if (argc < 3) {
            fprintf(stderr, "Usage: %s analyze <file.epl>\n", argv[0]);
            return 1;
        }
        return run_semantic_pipeline(argv[2]);
    }
    if (strcmp(cmd, "run") == 0) {
        int rc;
        if (argc < 3) {
            fprintf(stderr, "Usage: %s run <file.epl>\n", argv[0]);
            return 1;
        }
        rc = run_semantic_pipeline(argv[2]);
        if (rc != 0) {
            fprintf(stderr, "The program has errors and was not run.\n");
            return 1;
        }
        printf("--- running %s ---\n", argv[2]);
        rc = epsilon_run_tree(epsilon_get_parse_tree());
        return rc == 0 ? 0 : 1;
    }

    fprintf(stderr, "Unknown command: %s\n\n", cmd);
    print_usage(argv[0]);
    return 1;
}
