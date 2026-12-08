#ifndef EPSILON_PARSE_TREE_H
#define EPSILON_PARSE_TREE_H

#define EPSILON_MAX_TREE_NODES 65536
#define EPSILON_TREE_LEXEME_MAX 128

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

const char *epsilon_type_name(EpsilonType type);

#endif
