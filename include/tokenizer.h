#pragma once
#include <stdbool.h>
#include <stddef.h>

typedef enum { Q_NOQUOTE = 0, Q_SINGLE_QUOTE, Q_DOUBLE_QUOTE } quote_state_t;

typedef enum { TOK_WORD = 0, TOK_OPERATOR, TOK_IO_NUMBER } token_type_t;

typedef enum {
    OP_LOWER_THAN,          // <
    OP_GREATER_THAN,        // >
    OP_DOUBLE_LOWER_THAN,   // <<
    OP_DOUBLE_GREATER_THAN, // >>
    OP_OR,                  // ||
    OP_PIPE,                // |
    OP_AMPERSAND,           // &
    OP_AND,                 // &&
    OP_SEMICOLON,           // ;
    OP_LEFT_PARENTHESIS,    // (
    OP_RIGHT_PARENTHESIS,   // )
    OP_PIPE_AMPERSAND       // |&
} operator_kind_t;

typedef struct {
    char         *text;
    size_t        textLength;
    quote_state_t quoteState;
} token_segment_t;

typedef struct {
    token_segment_t *segments;
    size_t           segmentsLength;
    size_t           segmentsCapacity;
} word_t;

typedef struct token {
    token_type_t type;

    size_t start;
    size_t end;
    union {
        word_t          word;
        operator_kind_t operatorType;
    } kind;
} token_t;

token_t *token_new(void);
token_t *token_new_word(size_t start);
token_t *token_new_operator(operator_kind_t operatorType, size_t start, size_t end);

int token_add_segment(token_t *token, const char *s, size_t n, quote_state_t q);

void token_free(token_t *t);
void tokens_free(token_t **v, size_t len);

typedef struct {
    char  *buffer;
    size_t bufferLength;
    size_t bufferCapacity;
} tokenbuffer_t;

tokenbuffer_t *tokenbuffer_init(void);
void           tokenbuffer_free(tokenbuffer_t *tb);
void           tokenbuffer_recycle(tokenbuffer_t *tb);
int            tokenbuffer_append_char(tokenbuffer_t *tb, char c);
int            tokenbuffer_append_str(tokenbuffer_t *tb, const char *s, size_t n);

void  token_maybe_retype_io_number(token_t *t);
char *token_join_text(const token_t *t);

typedef struct {
    token_t **tokens;
    size_t    tokensLength;
    size_t    tokensCapacity;
} token_vector_t;

int  tokenvector_reserve(token_vector_t *tv, size_t need);
int  tokenvector_push(token_vector_t *tv, token_t *t);
void tokenvector_free(token_vector_t *tv);

typedef struct {
    const char *line;
    size_t      lineLength;
    size_t      lineIndex;

    tokenbuffer_t *tokenbuffer;

    token_t      *currentToken;
    bool          segmentIsActive;
    quote_state_t quoteState;

    token_vector_t tokenvector;

    int error;
} tokenizer_context_t;

int tokenize(const char *line, token_vector_t *out);
