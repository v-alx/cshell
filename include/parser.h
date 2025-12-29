#pragma once
#include "tokenizer.h"

typedef enum { ND_LIST, ND_ANDOR, ND_PIPE, ND_SIMPLE, ND_SUBSHELL } node_kind_t;
typedef enum { AO_AND, AO_OR } andor_op_t;

typedef struct {
    int             fileDescriptor;
    operator_kind_t operatorType;
    const token_t  *redirTarget;
    bool            heredocIsQuoted;
} redir_t;

typedef struct {
    const token_t **words;
    size_t          wordsLength;
    size_t          wordsCapacity;

    redir_t *redirs;
    size_t   redirsLength;
    size_t   redirsCapacity;
} simple_command_t;

typedef struct node {
    node_kind_t nodeKind;
    size_t      startPos;
    size_t      endPos;
    union {
        struct {
            struct node **elements;
            size_t        elementsNumber;
        } list;
        struct {
            struct node **elements;
            andor_op_t   *operators;
            size_t        elementsNumber;
        } andor;
        struct {
            struct node **elements;
            bool         *pipeStderr;
            size_t        elementsNumber;
        } pipe;
        struct {
            simple_command_t simpleCommand;
        } command;
        struct {
            struct node *body;
            redir_t     *trail;
            size_t       trailLength;
        } subshell;
    } kind;
} node_t;

typedef struct {
    const token_t *const *tokens;
    size_t                tokensLength;
    size_t                tokensIndex;
    int                   error;
    size_t                errorPos;
} parse_context_t;

node_t *parse_line(const token_vector_t *tv, parse_context_t *out_ctx);
void    free_ast(node_t *n);
