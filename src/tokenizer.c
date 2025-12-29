#include "tokenizer.h"
#include <assert.h>
#include <ctype.h>
#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static inline unsigned char current(const tokenizer_context_t* ctxt)
{
    assert(ctxt);
    return (ctxt->lineIndex < ctxt->lineLength) ? (unsigned char)ctxt->line[ctxt->lineIndex] : 0;
}

static inline unsigned char peek(const tokenizer_context_t* ctxt, size_t amount)
{
    assert(ctxt);
    if (ctxt->lineIndex < ctxt->lineLength && amount <= ctxt->lineLength - ctxt->lineIndex - 1) {
        return (unsigned char)ctxt->line[ctxt->lineIndex + amount];
    }
    return 0;
}

static inline void advance(tokenizer_context_t* ctxt, size_t amount)
{
    assert(ctxt);
    ctxt->lineIndex += amount;
}

static int tokenbuffer_grow(tokenbuffer_t* tokenbuffer, size_t need_cap)
{
    if (tokenbuffer->bufferCapacity >= need_cap)
        return EXIT_SUCCESS;
    size_t newcap = tokenbuffer->bufferCapacity ? tokenbuffer->bufferCapacity : 32;
    while (newcap < need_cap) {
        if (newcap > (SIZE_MAX / 2)) {
            errno = ENOMEM;
            return EXIT_FAILURE;
        }
        newcap *= 2;
    }
    char* tmp = (char*)realloc(tokenbuffer->buffer, newcap);
    if (!tmp)
        return EXIT_FAILURE;
    tokenbuffer->buffer = tmp;
    tokenbuffer->bufferCapacity = newcap;
    return EXIT_SUCCESS;
}

tokenbuffer_t* tokenbuffer_init(void)
{
    tokenbuffer_t* tokenbuffer = (tokenbuffer_t*)calloc(1, sizeof(*tokenbuffer));
    if (!tokenbuffer)
        return NULL;
    if (tokenbuffer_grow(tokenbuffer, 32) == EXIT_FAILURE) {
        free(tokenbuffer);
        return NULL;
    }
    tokenbuffer->buffer[0] = '\0';
    return tokenbuffer;
}

void tokenbuffer_free(tokenbuffer_t* tokenbuffer)
{
    if (!tokenbuffer) {
        return;
    }
    free(tokenbuffer->buffer);
    free(tokenbuffer);
}

void tokenbuffer_recycle(tokenbuffer_t* tokenbuffer)
{
    if (!tokenbuffer) {
        return;
    }
    tokenbuffer->bufferLength = 0;
    if (tokenbuffer->bufferCapacity) {
        tokenbuffer->buffer[0] = '\0';
    }
}

int tokenbuffer_append_char(tokenbuffer_t* tokenbuffer, char c)
{
    if (!tokenbuffer) {
        errno = EINVAL;
        return EXIT_FAILURE;
    }
    if (tokenbuffer_grow(tokenbuffer, tokenbuffer->bufferLength + 2) == EXIT_FAILURE)
        return EXIT_FAILURE;
    tokenbuffer->buffer[tokenbuffer->bufferLength++] = c;
    tokenbuffer->buffer[tokenbuffer->bufferLength] = '\0';
    return EXIT_SUCCESS;
}

int tokenbuffer_append_str(tokenbuffer_t* tokenbuffer, const char* str, size_t strLength)
{
    if (!tokenbuffer || (!str && strLength)) {
        errno = EINVAL;
        return EXIT_FAILURE;
    }

    if (tokenbuffer_grow(tokenbuffer, tokenbuffer->bufferLength + strLength + 1) == EXIT_FAILURE) {
        return EXIT_FAILURE;
    }

    if (strLength) {
        memcpy(tokenbuffer->buffer + tokenbuffer->bufferLength, str, strLength);
    }

    tokenbuffer->bufferLength += strLength;
    tokenbuffer->buffer[tokenbuffer->bufferLength] = '\0';
    return EXIT_SUCCESS;
}

static int word_reserve(word_t* word, size_t need)
{
    if (word->segmentsCapacity >= need) {
        return EXIT_SUCCESS;
    }

    size_t capacity = word->segmentsCapacity ? word->segmentsCapacity : 4;

    while (capacity < need) {
        if (capacity > SIZE_MAX / 2) {
            errno = ENOMEM;
            return EXIT_FAILURE;
        }
        capacity *= 2;
    }

    token_segment_t* tmp = (token_segment_t*)realloc(word->segments, capacity * sizeof(*word->segments));
    if (!tmp) {
        return EXIT_FAILURE;
    }

    word->segments = tmp;
    word->segmentsCapacity = capacity;
    return EXIT_SUCCESS;
}

static const char* operator_kind_to_str(operator_kind_t kind)
{
    switch (kind) {
    case OP_LOWER_THAN:
        return "<";
    case OP_GREATER_THAN:
        return ">";
    case OP_DOUBLE_LOWER_THAN:
        return "<<";
    case OP_DOUBLE_GREATER_THAN:
        return ">>";
    case OP_PIPE:
        return "|";
    case OP_OR:
        return "||";
    case OP_AMPERSAND:
        return "&";
    case OP_AND:
        return "&&";
    case OP_SEMICOLON:
        return ";";
    case OP_LEFT_PARENTHESIS:
        return "(";
    case OP_RIGHT_PARENTHESIS:
        return ")";
    case OP_PIPE_AMPERSAND:
        return "|&";
    }
    return "?";
}

static operator_kind_t operator_from_chars(unsigned char a, unsigned char b, int* consumed)
{
    if (a == '<' && b == '<') {
        *consumed = 2;
        return OP_DOUBLE_LOWER_THAN;
    }
    if (a == '>' && b == '>') {
        *consumed = 2;
        return OP_DOUBLE_GREATER_THAN;
    }
    if (a == '|' && b == '|') {
        *consumed = 2;
        return OP_OR;
    }
    if (a == '&' && b == '&') {
        *consumed = 2;
        return OP_AND;
    }
    if (a == '|' && b == '&') {
        *consumed = 2;
        return OP_PIPE_AMPERSAND;
    }

    *consumed = 1;
    switch (a) {
    case '<':
        return OP_LOWER_THAN;
    case '>':
        return OP_GREATER_THAN;
    case '|':
        return OP_PIPE;
    case '&':
        return OP_AMPERSAND;
    case ';':
        return OP_SEMICOLON;
    case '(':
        return OP_LEFT_PARENTHESIS;
    case ')':
        return OP_RIGHT_PARENTHESIS;
    default:
        return OP_SEMICOLON;
    }
    return 0;
}

static inline bool is_operator_start(unsigned char c)
{
    switch (c) {
    case '<':
    case '>':
    case '|':
    case '&':
    case ';':
    case '(':
    case ')':
        return true;
    default:
        return false;
    }
}

static bool seg_all_digits_unquoted(const token_segment_t* segment)
{
    if (!segment || segment->quoteState != Q_NOQUOTE || segment->textLength == 0)
        return false;
    for (size_t i = 0; i < segment->textLength; i++) {
        unsigned char c = (unsigned char)segment->text[i];
        // must cast unsigned char to avoid isdigit bugs
        if (!isdigit(c))
            return false;
    }
    return true;
}

static int segment_start(tokenizer_context_t* ctxt, quote_state_t q)
{
    if (ctxt->segmentIsActive)
        return EXIT_SUCCESS;
    tokenbuffer_recycle(ctxt->tokenbuffer);
    ctxt->segmentIsActive = true;
    ctxt->quoteState = q;
    if (!ctxt->currentToken) {
        ctxt->currentToken = token_new_word(ctxt->lineIndex);
        if (!ctxt->currentToken)
            return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}

static int segment_append(tokenizer_context_t* ctxt, char ch)
{
    if (!ctxt->segmentIsActive) {
        if (segment_start(ctxt, Q_NOQUOTE) == EXIT_FAILURE)
            return EXIT_FAILURE;
    }
    return tokenbuffer_append_char(ctxt->tokenbuffer, ch);
}

static int segment_finish_into_token(tokenizer_context_t* ctxt)
{
    if (!ctxt->segmentIsActive)
        return EXIT_SUCCESS;
    if (!ctxt->currentToken) {
        ctxt->currentToken = token_new_word(ctxt->lineIndex);
        if (!ctxt->currentToken)
            return EXIT_FAILURE;
    }
    if (token_add_segment(ctxt->currentToken, ctxt->tokenbuffer->buffer,
            ctxt->tokenbuffer->bufferLength, ctxt->quoteState)
        == EXIT_FAILURE)
        return EXIT_FAILURE;
    ctxt->segmentIsActive = false;
    ctxt->quoteState = Q_NOQUOTE;
    tokenbuffer_recycle(ctxt->tokenbuffer);
    ctxt->currentToken->end = ctxt->lineIndex;
    return EXIT_SUCCESS;
}

void token_free(token_t* token)
{
    if (!token) {
        return;
    }
    if (token->type == TOK_WORD || token->type == TOK_IO_NUMBER) {
        word_t* word = &token->kind.word;
        for (size_t i = 0; i < word->segmentsLength; i++) {
            free(word->segments[i].text);
        }
        free(word->segments);
    }
    free(token);
}

void tokens_free(token_t** vector, size_t len)
{
    if (!vector) {
        return;
    }
    for (size_t i = 0; i < len; i++) {
        token_free(vector[i]);
    }
    free(vector);
}

token_t* token_new_word(size_t startPos)
{
    token_t* token = (token_t*)calloc(1, sizeof(*token));
    if (!token) {
        return NULL;
    }
    token->type = TOK_WORD;
    token->start = startPos;
    token->end = startPos;
    return token;
}

token_t* token_new_operator(operator_kind_t operatorKind, size_t startPos, size_t endPos)
{
    token_t* token = (token_t*)calloc(1, sizeof(*token));
    if (!token) {
        return NULL;
    }
    token->type = TOK_OPERATOR;
    token->start = startPos;
    token->end = endPos;
    token->kind.operatorType = operatorKind;
    return token;
}

int token_add_segment(token_t* token, const char* inputText, size_t inputTextLength,
    quote_state_t quoteState)
{
    if (!token || (!inputText && inputTextLength)) {
        errno = EINVAL;
        return EXIT_FAILURE;
    }

    if (word_reserve(&token->kind.word, token->kind.word.segmentsLength + 1) < 0) {
        return EXIT_FAILURE;
    }

    token_segment_t* segment = &token->kind.word.segments[token->kind.word.segmentsLength++];
    segment->quoteState = quoteState;
    segment->textLength = inputTextLength;

    if (inputTextLength) {
        segment->text = (char*)calloc(inputTextLength + 1, sizeof(char));
        if (!segment->text) {
            token->kind.word.segmentsLength--;
            return EXIT_FAILURE;
        }
        memcpy(segment->text, inputText, inputTextLength);
        segment->text[inputTextLength] = '\0';
    } else {
        segment->text = (char*)calloc(1, sizeof(char));
        if (!segment->text) {
            token->kind.word.segmentsLength--;
            return EXIT_FAILURE;
        }
        segment->text[0] = '\0';
    }
    return EXIT_SUCCESS;
}

void token_check_io_number(token_t* token)
{
    if (!token || token->type != TOK_WORD)
        return;
    const word_t* word = &token->kind.word;
    if (word->segmentsLength == 1 && seg_all_digits_unquoted(&word->segments[0])) {
        token->type = TOK_IO_NUMBER;
    }
}

char* token_join_text(const token_t* token)
{
    if (!token) {
        return NULL;
    }

    // process operator token types
    if (token->type == TOK_OPERATOR) {
        const char* operator = operator_kind_to_str(token->kind.operatorType);
        size_t operatorLength = strlen(operator);
        char* output = (char*)calloc(operatorLength + 1, sizeof(char));
        if (!output) {
            return NULL;
        }
        memcpy(output, operator, operatorLength + 1);
        return output;
    }

    // calculate the maximum capacity (sum of all segments lengths)
    const word_t* word = &token->kind.word;

    size_t outputMaxCapacity = 0;
    for (size_t i = 0; i < word->segmentsLength; i++) {
        outputMaxCapacity += word->segments[i].textLength;
    }

    char* output = (char*)calloc(outputMaxCapacity + 1, sizeof(char));
    if (!output) {
        return NULL;
    }

    size_t outputIndex = 0; // position in the output vector
    for (size_t segmentIndex = 0; segmentIndex < word->segmentsLength; segmentIndex++) {

        const token_segment_t* segment = &word->segments[segmentIndex];
        const char* segmentText = segment->text;
        size_t segmentLength = segment->textLength;

        if (segment->quoteState == Q_SINGLE_QUOTE) {
            memcpy(output + outputIndex, segmentText, segmentLength);
            outputIndex += segmentLength;
        } else if (segment->quoteState == Q_DOUBLE_QUOTE) {
            for (size_t i = 0; i < segmentLength; i++) {
                // process escaped ", \, $ and `. For other characters keep '\'
                if (segmentText[i] == '\\' && i + 1 < segmentLength && (segmentText[i + 1] == '"' || segmentText[i + 1] == '\\' || segmentText[i + 1] == '$' || segmentText[i + 1] == '`')) {
                    output[outputIndex++] = segmentText[++i];
                } else {
                    output[outputIndex++] = segmentText[i];
                }
            }
        } else {
            for (size_t i = 0; i < segmentLength; i++) {
                if (segmentText[i] == '\\' && i + 1 < segmentLength) {
                    output[outputIndex++] = segmentText[++i];
                } else {
                    output[outputIndex++] = segmentText[i];
                }
            }
        }
    }
    output[outputIndex] = '\0'; // all arguments must be NULL terminated
    return output;
}

static int token_finish_and_push(tokenizer_context_t* ctxt)
{
    if (segment_finish_into_token(ctxt) == EXIT_FAILURE) {
        return EXIT_FAILURE;
    }

    if (!ctxt->currentToken) {
        return EXIT_SUCCESS;
    }

    token_check_io_number(ctxt->currentToken);
    if (tokenvector_push(&ctxt->tokenvector, ctxt->currentToken) == EXIT_FAILURE) {
        return EXIT_FAILURE;
    }

    ctxt->currentToken = NULL;
    return EXIT_SUCCESS;
}

static int token_push_operator(tokenizer_context_t* ctxt)
{
    if (token_finish_and_push(ctxt) == EXIT_FAILURE) {
        return EXIT_FAILURE;
    }

    unsigned char a = current(ctxt);
    unsigned char b = peek(ctxt, 1);

    int consumed = 0;
    operator_kind_t k = operator_from_chars(a, b, &consumed);

    size_t start = ctxt->lineIndex;
    size_t end = start + (size_t)consumed;

    token_t* op = token_new_operator(k, start, end);
    if (!op) {
        return EXIT_FAILURE;
    }

    advance(ctxt, (size_t)consumed);

    if (tokenvector_push(&ctxt->tokenvector, op) == EXIT_FAILURE) {
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}

int tokenvector_reserve(token_vector_t* tokenvector, size_t need)
{
    if (!tokenvector) {
        errno = EINVAL;
        return EXIT_FAILURE;
    }
    if (tokenvector->tokensCapacity >= need) {
        return EXIT_SUCCESS;
    }
    size_t newcap = tokenvector->tokensCapacity ? tokenvector->tokensCapacity : 8;
    while (newcap < need) {
        if (newcap > SIZE_MAX / 2) {
            errno = ENOMEM;
            return EXIT_FAILURE;
        }
        newcap *= 2;
    }
    token_t** tmp = (token_t**)realloc(tokenvector->tokens, newcap * sizeof(*tokenvector->tokens));
    if (!tmp) {
        return EXIT_FAILURE;
    }
    tokenvector->tokens = tmp;
    tokenvector->tokensCapacity = newcap;
    return EXIT_SUCCESS;
}

int tokenvector_push(token_vector_t* tokenvector, token_t* token)
{
    if (tokenvector_reserve(tokenvector, tokenvector->tokensLength + 1) != EXIT_SUCCESS) {
        return EXIT_FAILURE;
    }
    tokenvector->tokens[tokenvector->tokensLength++] = token;
    return EXIT_SUCCESS;
}

void tokenvector_free(token_vector_t* tokenvector)
{
    if (!tokenvector) {
        return;
    }
    tokens_free(tokenvector->tokens, tokenvector->tokensLength);
    tokenvector->tokens = NULL;
    tokenvector->tokensLength = tokenvector->tokensCapacity = 0;
}

static int ctxt_init(tokenizer_context_t* ctxt, const char* line)
{
    memset(ctxt, 0, sizeof(*ctxt));
    ctxt->line = line ? line : "";
    ctxt->lineLength = line ? strlen(line) : 0;
    ctxt->tokenbuffer = tokenbuffer_init();
    if (!ctxt->tokenbuffer) {
        return EXIT_FAILURE;
    }
    ctxt->quoteState = Q_NOQUOTE;
    return EXIT_SUCCESS;
}

static void ctxt_free(tokenizer_context_t* ctxt)
{
    if (!ctxt) {
        return;
    }
    if (ctxt->tokenbuffer) {
        tokenbuffer_free(ctxt->tokenbuffer);
    }
    if (ctxt->currentToken) {
        token_free(ctxt->currentToken);
    }
    tokenvector_free(&ctxt->tokenvector);
}

int tokenize(const char* line, token_vector_t* output)
{
    if (!output) {
        errno = EINVAL;
        return EXIT_FAILURE;
    }

    tokenizer_context_t ctxt;
    if (ctxt_init(&ctxt, line) == EXIT_FAILURE) {
        return EXIT_FAILURE;
    }

    while (ctxt.lineIndex < ctxt.lineLength) {
        unsigned char c = current(&ctxt);

        // whitespace encountered
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
            // if there is an active segment that is some kind of quote ->
            // continue building
            if (ctxt.segmentIsActive && ctxt.quoteState != Q_NOQUOTE) {
                if (segment_append(&ctxt, (char)c) == EXIT_FAILURE) {
                    goto fail;
                }
                advance(&ctxt, 1);
                continue;
            }
            // if the active segment was unquoted -> finish the segment
            if (token_finish_and_push(&ctxt) == EXIT_FAILURE) {
                goto fail;
            }
            advance(&ctxt, 1);
            continue;
        }

        // single or double quote encountered
        if (c == '\'' || c == '"') {
            quote_state_t here = (c == '\'') ? Q_SINGLE_QUOTE : Q_DOUBLE_QUOTE;

            // if there is no segment active, start segment with encountered
            // quote
            if (!ctxt.segmentIsActive) {
                if (segment_start(&ctxt, here) == EXIT_FAILURE)
                    goto fail;
                advance(&ctxt, 1);
                continue;
            }
            if (ctxt.quoteState == Q_NOQUOTE) {
                if (segment_finish_into_token(&ctxt) == EXIT_FAILURE) {
                    goto fail;
                }
                if (segment_start(&ctxt, here) == EXIT_FAILURE) {
                    goto fail;
                }
                advance(&ctxt, 1);
                continue;
            }
            // if the current segment quote is the same as the encountered one,
            // the segment is finished
            if (ctxt.quoteState == here) {
                if (segment_finish_into_token(&ctxt) == EXIT_FAILURE)
                    goto fail;
                advance(&ctxt, 1);
                continue;
            }
            // if there is a different quote, treat as literal
            if (segment_append(&ctxt, (char)c) == EXIT_FAILURE) {
                goto fail;
            }
            advance(&ctxt, 1);
            continue;
        }

        // if there is an operator character encountered go thorugh operator
        // token procedure (unless inside quotes, where it should be literal)
        if (is_operator_start(c)) {
            if (ctxt.segmentIsActive && ctxt.quoteState != Q_NOQUOTE) {
                if (segment_append(&ctxt, (char)c) == EXIT_FAILURE) {
                    goto fail;
                }
                advance(&ctxt, 1);
                continue;
            }
            if (token_push_operator(&ctxt) == EXIT_FAILURE) {
                goto fail;
            }
            continue;
        }

        // escape sequence start
        if (c == '\\') {

            // ensure there is a segment active
            if (!ctxt.segmentIsActive) {
                if (segment_start(&ctxt, Q_NOQUOTE) == EXIT_FAILURE) {
                    goto fail;
                }
            }

            // if we are in a single quote segment append the \ as literal
            if (ctxt.quoteState == Q_SINGLE_QUOTE) {
                if (segment_append(&ctxt, '\\') == EXIT_FAILURE) {
                    goto fail;
                }
                advance(&ctxt, 1);
                continue;
            }

            unsigned char n = peek(&ctxt, 1);

            if (ctxt.quoteState == Q_DOUBLE_QUOTE) {
                if (n && (n == '"' || n == '\\' || n == '$' || n == '`')) {
                    if (segment_append(&ctxt, (char)n) == EXIT_FAILURE) {
                        goto fail;
                    }
                    advance(&ctxt, 2);
                } else {
                    if (segment_append(&ctxt, '\\') == EXIT_FAILURE) {
                        goto fail;
                    }
                    advance(&ctxt, 1);
                }
                continue;
            }

            if (n) {
                if (segment_append(&ctxt, (char)n) == EXIT_FAILURE) {
                    goto fail;
                }
                advance(&ctxt, 2);
            } else {
                if (segment_append(&ctxt, '\\') == EXIT_FAILURE) {
                    goto fail;
                }
                advance(&ctxt, 1);
            }
            continue;
        }

        // normal character
        if (segment_append(&ctxt, (char)c) == EXIT_FAILURE) {
            goto fail;
        }
        advance(&ctxt, 1);
    }

    if (token_finish_and_push(&ctxt) == EXIT_FAILURE) {
        goto fail;
    }

    *output = ctxt.tokenvector;
    ctxt.tokenvector = (token_vector_t) { 0 };
    ctxt_free(&ctxt);
    return EXIT_SUCCESS;

fail:
    ctxt.error = errno ? errno : EINVAL;
    ctxt_free(&ctxt);
    return EXIT_FAILURE;
}
