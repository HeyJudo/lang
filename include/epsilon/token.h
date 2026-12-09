/*
 * token.h - the list of token types, shared by the lexer and the parser.
 *
 * The lexer decides which token type each word is and writes its NAME in the
 * Symbol Table. The parser reads that name and turns it back into the same
 * type. Both need the same list in the same order, so it lives here once.
 * The semantic analyzer also uses it (to know which operator a node holds).
 */
#ifndef EPSILON_TOKEN_H
#define EPSILON_TOKEN_H

/*
 * SIZE LIMITS THAT EVERY STAGE SHARES. The lexer enforces them, so a later
 * stage never meets a name or literal it cannot hold.
 *   EPSILON_LEXEME_MAX  buffer for one token's text, with the '\0' (so a token
 *                       may be at most 127 characters; for a string literal
 *                       that includes both quotes).
 *   EPSILON_IDENT_MAX   longest variable name, in characters.
 */
#define EPSILON_LEXEME_MAX 128
#define EPSILON_IDENT_MAX  63

/*
 * Every kind of token gets a number. TOKEN_TYPE_COUNT is not a token; it is
 * just "how many token types there are". Groups, in order: special tokens
 * (ERROR, EOF, NEWLINE, comments), identifier and literals, keywords,
 * statistics functions, noise words, then the operators and punctuation.
 * The parser tests ranges of this list (for example "any keyword"), so the
 * order matters.
 */
typedef enum {
    TOKEN_ERROR,
    TOKEN_END_OF_FILE,
    TOKEN_NEWLINE,
    TOKEN_LINE_COMMENT,
    TOKEN_BLOCK_COMMENT,
    TOKEN_IDENTIFIER,
    TOKEN_INTEGER_LITERAL,
    TOKEN_DECIMAL_LITERAL,
    TOKEN_CHARACTER_LITERAL,
    TOKEN_STRING_LITERAL,
    TOKEN_KEYWORD_INTEGER,
    TOKEN_KEYWORD_DECIMAL,
    TOKEN_KEYWORD_CHARACTER,
    TOKEN_KEYWORD_STRING,
    TOKEN_KEYWORD_BOOLEAN,
    TOKEN_KEYWORD_VECTOR,
    TOKEN_KEYWORD_INPUT,
    TOKEN_KEYWORD_PRINT,
    TOKEN_KEYWORD_IF,
    TOKEN_KEYWORD_ELIF,
    TOKEN_KEYWORD_ELSE,
    TOKEN_KEYWORD_WHILE,
    TOKEN_KEYWORD_AND,
    TOKEN_KEYWORD_OR,
    TOKEN_KEYWORD_NOT,
    TOKEN_KEYWORD_TRUE,
    TOKEN_KEYWORD_FALSE,
    TOKEN_FUNCTION_MEAN,
    TOKEN_FUNCTION_MEDIAN,
    TOKEN_FUNCTION_MODE,
    TOKEN_FUNCTION_VARIANCE,
    TOKEN_NOISE_WORD_LET,
    TOKEN_NOISE_WORD_THE,
    TOKEN_NOISE_WORD_OF,
    TOKEN_NOISE_WORD_FROM,
    TOKEN_NOISE_WORD_USING,
    TOKEN_PLUS,
    TOKEN_MINUS,
    TOKEN_MULTIPLY,
    TOKEN_DIVIDE,
    TOKEN_FLOOR_DIVIDE,
    TOKEN_MODULO,
    TOKEN_EXPONENT,
    TOKEN_ASSIGN,
    TOKEN_PLUS_ASSIGN,
    TOKEN_MINUS_ASSIGN,
    TOKEN_MULTIPLY_ASSIGN,
    TOKEN_DIVIDE_ASSIGN,
    TOKEN_MODULO_ASSIGN,
    TOKEN_EXPONENT_ASSIGN,
    TOKEN_EQUAL,
    TOKEN_NOT_EQUAL,
    TOKEN_LESS_THAN,
    TOKEN_GREATER_THAN,
    TOKEN_LESS_THAN_OR_EQUAL,
    TOKEN_GREATER_THAN_OR_EQUAL,
    TOKEN_LEFT_PARENTHESIS,
    TOKEN_RIGHT_PARENTHESIS,
    TOKEN_LEFT_BRACKET,
    TOKEN_RIGHT_BRACKET,
    TOKEN_LEFT_BRACE,
    TOKEN_RIGHT_BRACE,
    TOKEN_COMMA,
    TOKEN_COLON,
    TOKEN_TYPE_COUNT
} EpsilonTokenType;

/* The name written in the Symbol Table for each type, e.g. TOKEN_IDENTIFIER
 * -> "IDENT". Used to print tokens and to turn a name back into a type. */
extern const char *const epsilon_token_names[TOKEN_TYPE_COUNT];

/* The reverse: "KW_IF" -> TOKEN_KEYWORD_IF. Returns -1 for an unknown name. */
int epsilon_token_from_name(const char *name);

#endif
