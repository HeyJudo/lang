/*
 * parse_tree.h - the shape of the parse tree the parser hands to the semantic
 * analyzer. The parser fills it; the semantic analyzer reads it and fills the
 * two "decoration" arrays (dataType, symbolIndex).
 *
 * The tree is stored in plain arrays, one array per property, and a node is
 * just a number: kind[n], token[n], line[n], lexeme[n] describe node n, and
 * firstChild[n] / nextSibling[n] link it to others (-1 = none). Fixed size, no
 * malloc.
 */
#ifndef EPSILON_PARSE_TREE_H
#define EPSILON_PARSE_TREE_H

#include "epsilon/token.h"

/* Most nodes the tree can hold, and the longest text kept for one node. A
 * program bigger than this sets "overflow" and the semantic analyzer reports
 * it. */
#define EPSILON_MAX_SYMBOLS 4096     /* most variables a program may declare */
#define EPSILON_MAX_TREE_NODES 262144
#define EPSILON_TREE_LEXEME_MAX EPSILON_LEXEME_MAX

/* What a node is: one kind per grammar rule (NODE_IF_STMT is <if_stmt>, ...)
 * plus NODE_TOKEN for a leaf that holds a real token. */
typedef enum {
    NODE_TOKEN = 0,
    NODE_PROGRAM,
    NODE_STATEMENT,
    NODE_BLOCK,
    NODE_DECLARATION,
    NODE_DATA_TYPE,
    NODE_DECLARATOR,
    NODE_VECTOR_LIT,
    NODE_INPUT_STMT,
    NODE_OUTPUT_STMT,
    NODE_OUTPUT_CONTENT,
    NODE_STRING_OUTPUT,
    NODE_VARIABLE_OUTPUT,
    NODE_MIXED_OUTPUT,
    NODE_OUTPUT_LIST,
    NODE_ASSIGNMENT,
    NODE_ASSIGN_OP,
    NODE_IF_STMT,
    NODE_WHILE_STMT,
    NODE_CONDITION,
    NODE_EXPRESSION,
    NODE_OR_EXPR,
    NODE_AND_EXPR,
    NODE_REL_EXPR,
    NODE_ADD_EXPR,
    NODE_MUL_EXPR,
    NODE_UNARY,
    NODE_POWER,
    NODE_PRIMARY,
    NODE_INDEX,
    NODE_FUNC_CALL,
    NODE_TERMINATOR,
    NODE_SYNTAX_ERROR
} EpsilonNodeKind;

/* The data types of the language, plus TYPE_NONE ("not decided yet") and
 * TYPE_ERROR ("a mistake was already reported here"). */
typedef enum {
    TYPE_NONE = 0,
    TYPE_INTEGER,
    TYPE_DECIMAL,
    TYPE_CHARACTER,
    TYPE_STRING,
    TYPE_BOOLEAN,
    TYPE_VECTOR,
    TYPE_ERROR,
    TYPE_COUNT
} EpsilonType;

/*
 * THE TREE. kind/token/line/lexeme say what each node is; firstChild,
 * lastChild and nextSibling give the shape. dataType and symbolIndex start
 * empty and are filled in later by the semantic analyzer.
 */
typedef struct {
    int root;
    int count;
    int overflow;
    int kind[EPSILON_MAX_TREE_NODES];
    int token[EPSILON_MAX_TREE_NODES];
    int line[EPSILON_MAX_TREE_NODES];
    char lexeme[EPSILON_MAX_TREE_NODES][EPSILON_TREE_LEXEME_MAX];
    int firstChild[EPSILON_MAX_TREE_NODES];
    int lastChild[EPSILON_MAX_TREE_NODES];
    int nextSibling[EPSILON_MAX_TREE_NODES];
    /* Stage 3 semantic decoration arrays (Sebesta Ch. 3 §3.4) */
    int dataType[EPSILON_MAX_TREE_NODES];
    int symbolIndex[EPSILON_MAX_TREE_NODES];
} EpsilonParseTree;

/* The word for a type; defined in token.c. */
const char *epsilon_type_name(EpsilonType type);

#endif
