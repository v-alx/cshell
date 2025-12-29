#include "parser.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static node_t* parse_simplecommand(parse_context_t* ctxt);
static node_t* parse_pipeline(parse_context_t* ctxt);
static node_t* parse_andor(parse_context_t* ctxt);
static node_t* parse_list(parse_context_t* ctxt);
static node_t* parse_subshell(parse_context_t* ctxt);
static node_t* parse_command(parse_context_t* ctxt);

static inline const token_t* current(parse_context_t* ctxt)
{
    return (ctxt->tokensIndex < ctxt->tokensLength) ? ctxt->tokens[ctxt->tokensIndex] : NULL;
}
static inline const token_t* prev(parse_context_t* ctxt)
{
    return (ctxt->tokensIndex ? ctxt->tokens[ctxt->tokensIndex - 1] : NULL);
}
static inline const token_t* advance(parse_context_t* ctxt)
{
    return (ctxt->tokensIndex < ctxt->tokensLength) ? ctxt->tokens[ctxt->tokensIndex++] : NULL;
}

static inline int operator_is_boundary(operator_kind_t kind)
{
    switch (kind) {
    case OP_PIPE:
    case OP_OR:
    case OP_AND:
    case OP_SEMICOLON:
    case OP_RIGHT_PARENTHESIS:
    case OP_PIPE_AMPERSAND:
        return 1;
    default:
        return 0;
    }
}

static inline int operator_is_redir(operator_kind_t kind)
{
    switch (kind) {
    case OP_LOWER_THAN:
    case OP_GREATER_THAN:
    case OP_DOUBLE_GREATER_THAN:
    case OP_DOUBLE_LOWER_THAN:
        return 1;
    default:
        return 0;
    }
}

static inline bool token_is_word(const token_t* token)
{
    return token && (token->type == TOK_WORD || token->type == TOK_IO_NUMBER);
}

static bool token_has_any_quote(const token_t* token)
{
    if (!token || (token->type != TOK_WORD && token->type != TOK_IO_NUMBER)) {
        return false;
    }
    const word_t* word = &token->kind.word;
    for (size_t i = 0; i < word->segmentsLength; i++) {
        if (word->segments[i].quoteState != Q_NOQUOTE) {
            return true;
        }
    }
    return false;
}

static inline void set_error(parse_context_t* ctxt, int error, size_t pos)
{
    ctxt->error = error;
    ctxt->errorPos = pos;
}

static int simplecommand_push_word(simple_command_t* simplecommand, const token_t* token)
{
    if (simplecommand->wordsLength == simplecommand->wordsCapacity) {
        size_t newCapacity = simplecommand->wordsCapacity ? simplecommand->wordsCapacity * 2 : 4;
        const token_t** tmp = (const token_t**)realloc(simplecommand->words,
            newCapacity * sizeof(*simplecommand->words));
        if (!tmp) {
            errno = ENOMEM;
            return EXIT_FAILURE;
        }
        simplecommand->words = tmp;
        simplecommand->wordsCapacity = newCapacity;
    }
    simplecommand->words[simplecommand->wordsLength++] = token;
    return EXIT_SUCCESS;
}

static int simplecommand_push_redir(simple_command_t* simplecommand, redir_t redir)
{
    if (simplecommand->redirsLength == simplecommand->redirsCapacity) {
        size_t newCapacity = simplecommand->redirsCapacity ? simplecommand->redirsCapacity * 2 : 4;
        redir_t* tmp = (redir_t*)realloc(simplecommand->redirs, newCapacity * sizeof(*simplecommand->redirs));
        if (!tmp) {
            errno = ENOMEM;
            return EXIT_FAILURE;
        }
        simplecommand->redirs = tmp;
        simplecommand->redirsCapacity = newCapacity;
    }
    simplecommand->redirs[simplecommand->redirsLength++] = redir;
    return EXIT_SUCCESS;
}

static node_t* node_new(node_kind_t kind)
{
    node_t* node = (node_t*)calloc(1, sizeof(*node));
    if (!node) {
        errno = ENOMEM;
        return NULL;
    }
    node->nodeKind = kind;
    return node;
}

static node_t* parse_simplecommand(parse_context_t* ctxt)
{
    if (!ctxt) {
        errno = EFAULT;
        return NULL;
    }

    size_t startIndex = ctxt->tokensIndex;
    simple_command_t simplecommand = { 0 };

    while (ctxt->tokensIndex < ctxt->tokensLength) {
        const token_t* token = current(ctxt);
        if (!token) {
            break;
        }

        if (token->type == TOK_OPERATOR) {
            operator_kind_t operatorType = token->kind.operatorType;

            if (operator_is_redir(operatorType)) {
                int fileDescriptor = -1;

                const token_t* prev_token = prev(ctxt);
                if (prev_token && prev_token->type == TOK_IO_NUMBER) {
                    if (simplecommand.wordsLength && simplecommand.words[simplecommand.wordsLength - 1] == prev_token) {
                        simplecommand.wordsLength--;

                        char* tmp = token_join_text(prev_token);
                        if (tmp) {
                            fileDescriptor = atoi(tmp);
                            free(tmp);
                        } else {
                            fileDescriptor = 0;
                        }
                    }
                }

                advance(ctxt);

                const token_t* redirTarget = current(ctxt);
                if (!token_is_word(redirTarget)) {
                    errno = EINVAL;
                    goto fail;
                }

                advance(ctxt);

                redir_t redir = { .fileDescriptor = fileDescriptor,
                    .operatorType = operatorType,
                    .redirTarget = redirTarget,
                    .heredocIsQuoted = false };

                if (operatorType == OP_DOUBLE_LOWER_THAN) {
                    redir.heredocIsQuoted = token_has_any_quote(redirTarget);
                }

                if (simplecommand_push_redir(&simplecommand, redir) == EXIT_FAILURE) {
                    errno = EINVAL;
                    goto fail;
                }

                continue;
            }

            if (operator_is_boundary(operatorType)) {
                break;
            }
            break;
        }
        if (token_is_word(token)) {
            if (simplecommand_push_word(&simplecommand, token) == EXIT_FAILURE) {
                errno = EINVAL;
                goto fail;
            }
            advance(ctxt);
            continue;
        }
        break;
    }

    node_t* simplecommandNode = node_new(ND_SIMPLE);
    if (!simplecommandNode) {
        errno = ENOMEM;
        goto fail;
    }

    simplecommandNode->kind.command.simpleCommand = simplecommand;
    simplecommandNode->startPos = (startIndex < ctxt->tokensLength ? ctxt->tokens[startIndex]->start : 0);
    simplecommandNode->endPos = (ctxt->tokensIndex ? ctxt->tokens[ctxt->tokensIndex - 1]->end
                                                   : simplecommandNode->startPos);
    return simplecommandNode;

fail:
    set_error(ctxt, errno, current(ctxt) ? current(ctxt)->start : 0);
    free(simplecommand.words);
    free(simplecommand.redirs);
    return NULL;
}

static node_t* parse_pipeline(parse_context_t* ctxt)
{
    if (!ctxt) {
        errno = EFAULT;
        return NULL;
    }

    node_t** stages = NULL;
    size_t length = 0;
    size_t capacity = 0;
    bool* pipeStderr = NULL;

    node_t* firstStage = parse_command(ctxt);
    if (!firstStage) {
        errno = ENOMEM;
        return NULL;
    }

    // push first stage
    stages = (node_t**)calloc(2, sizeof(*stages));
    pipeStderr = (bool*)calloc(2, sizeof(*pipeStderr));
    if (!stages || !pipeStderr) {
        errno = ENOMEM;
        goto fail;
    }
    stages[length++] = firstStage;
    capacity = 2;
    pipeStderr[0] = false;

    while (ctxt->tokensIndex < ctxt->tokensLength) {
        const token_t* token = current(ctxt);

        if (!token || token->type != TOK_OPERATOR) {
            break;
        }

        if (token->kind.operatorType != OP_PIPE && token->kind.operatorType != OP_PIPE_AMPERSAND) {
            break;
        }

        bool stderrSecondPart = (token->kind.operatorType == OP_PIPE_AMPERSAND);

        advance(ctxt);

        node_t* rightSide = parse_command(ctxt);
        if (!rightSide) {
            errno = ENOMEM;
            goto fail;
        }

        if (length == capacity) {
            size_t newCapacity = capacity * 2;

            void* tmpStages = realloc(stages, newCapacity * sizeof(*stages));
            void* tmpPipeStderr = realloc(pipeStderr, newCapacity * sizeof(*pipeStderr));
            if (!tmpStages || !tmpPipeStderr) {
                free(tmpStages);
                free(tmpPipeStderr);

                errno = ENOMEM;
                goto fail;
            }

            stages = tmpStages;
            pipeStderr = tmpPipeStderr;
            capacity = newCapacity;
        }
        stages[length] = rightSide;
        pipeStderr[length] = stderrSecondPart;
        length++;
    }

    // only a simple command -> no pipeline
    if (length == 1) {
        node_t* onlyStage = stages[0];
        free(stages);
        free(pipeStderr);
        return onlyStage;
    }

    node_t* pipeNode = node_new(ND_PIPE);
    if (!pipeNode) {
        errno = ENOMEM;
        goto fail;
    }
    pipeNode->kind.pipe.elements = stages;
    pipeNode->kind.pipe.elementsNumber = length;
    pipeNode->kind.pipe.pipeStderr = pipeStderr;
    pipeNode->startPos = stages[0]->startPos;
    pipeNode->endPos = stages[length - 1]->endPos;
    return pipeNode;

fail:
    set_error(ctxt, errno, current(ctxt) ? current(ctxt)->start : 0);
    for (size_t i = 0; i < length; i++) {
        if (stages[i]) {
            free_ast(stages[i]);
        }
    }
    free(stages);
    free(pipeStderr);
    free_ast(firstStage);
    return NULL;
}

static node_t* parse_andor(parse_context_t* ctxt)
{
    if (!ctxt) {
        errno = EFAULT;
        return NULL;
    }

    node_t* leftSide = parse_pipeline(ctxt);
    if (!leftSide) {
        errno = ENOMEM;
        return NULL;
    }

    node_t** elements = NULL;
    size_t length = 0;
    size_t capacity = 0;
    andor_op_t* operators = NULL;
    size_t operatorsLength = 0;
    size_t operatorsCapacity = 0;

    capacity = 2;
    elements = (node_t**)calloc(capacity, sizeof(*elements));
    if (!elements) {
        errno = ENOMEM;
        goto fail;
    }
    elements[length++] = leftSide;

    while (ctxt->tokensIndex < ctxt->tokensLength) {
        const token_t* token = current(ctxt);
        if (!token || token->type != TOK_OPERATOR) {
            break;
        }

        andor_op_t operator;
        if (token->kind.operatorType == OP_AND) {
            operator = AO_AND;
        } else if (token->kind.operatorType == OP_OR) {
            operator = AO_OR;
        } else {
            break;
        }

        advance(ctxt);

        node_t* rightSide = parse_pipeline(ctxt);
        if (!rightSide) {
            errno = EINVAL;
            goto fail;
        }

        if (length == capacity) {
            size_t newCapacity = capacity ? capacity * 2 : 2;
            node_t** tmpElements = (node_t**)realloc(elements, newCapacity * sizeof(*elements));
            if (!tmpElements) {
                free_ast(rightSide);
                errno = ENOMEM;
                goto fail;
            }
            elements = tmpElements;
            capacity = newCapacity;
        }
        if (operatorsLength == operatorsCapacity) {
            size_t newCapacity = operatorsCapacity ? operatorsCapacity * 2 : 2;
            andor_op_t* tmpOperators = (andor_op_t*)realloc(operators, newCapacity * sizeof(*tmpOperators));
            if (!tmpOperators) {
                free_ast(rightSide);
                errno = ENOMEM;
                goto fail;
            }
            operators = tmpOperators;
            operatorsCapacity = newCapacity;
        }
        operators[operatorsLength++] = operator;
        elements[length++] = rightSide;
    }

    if (length == 1) {
        node_t* onlyElement = elements[0];
        free(elements);
        free(operators);
        return onlyElement;
    }

    node_t* andorNode = node_new(ND_ANDOR);
    if (!andorNode) {
        errno = ENOMEM;
        goto fail;
    }
    andorNode->kind.andor.elements = elements;
    andorNode->kind.andor.operators = operators;
    andorNode->kind.andor.elementsNumber = length;
    andorNode->startPos = elements[0]->startPos;
    andorNode->endPos = elements[length - 1]->endPos;
    return andorNode;

fail:
    set_error(ctxt, errno, current(ctxt) ? current(ctxt)->start : 0);
    for (size_t i = 0; i < length; i++)
        free_ast(elements[i]);
    free(elements);
    free(operators);
    free(leftSide);
    return NULL;
}

static node_t* parse_list(parse_context_t* ctxt)
{
    if (!ctxt) {
        errno = EFAULT;
        return NULL;
    }

    node_t** elements = NULL;
    size_t length = 0;
    size_t capacity = 0;

    node_t* stage = parse_andor(ctxt);
    if (!stage) {
        errno = EINVAL;
        goto fail;
    }

    do {
        if (length == capacity) {
            size_t newCapacity = capacity ? capacity * 2 : 2;

            node_t** tmp = (node_t**)realloc(elements, newCapacity * sizeof(*elements));
            if (!tmp) {
                errno = ENOMEM;
                goto fail;
            }
            elements = tmp;
            capacity = newCapacity;
        }
        elements[length++] = stage;

        const token_t* token = current(ctxt);
        if (!token || token->type != TOK_OPERATOR || token->kind.operatorType != OP_SEMICOLON) {
            break;
        }

        advance(ctxt);

        stage = parse_andor(ctxt);
    } while (stage);

    if (length == 1) {
        node_t* onlyElement = elements[0];
        free(elements);
        return onlyElement;
    }

    node_t* listNode = node_new(ND_LIST);
    if (!listNode) {
        errno = ENOMEM;
        goto fail;
    }
    listNode->kind.list.elements = elements;
    listNode->kind.list.elementsNumber = length;
    listNode->startPos = elements[0]->startPos;
    listNode->endPos = elements[length - 1]->endPos;
    return listNode;

fail:
    set_error(ctxt, errno, current(ctxt) ? current(ctxt)->start : 0);
    if (elements) {
        for (size_t i = 0; i < length; i++)
            free_ast(elements[i]);
        free(elements);
    }
    free_ast(stage);
    return NULL;
}

node_t* parse_line(const token_vector_t* tokenvector, parse_context_t* output)
{
    if (!tokenvector || !output) {
        errno = EFAULT;
        return NULL;
    }

    parse_context_t ctxt = { .tokens = (const token_t* const*)tokenvector->tokens,
        .tokensLength = tokenvector->tokensLength,
        .tokensIndex = 0,
        .error = 0,
        .errorPos = 0 };
    node_t* root = parse_list(&ctxt);
    if (!root) {
        if (output)
            *output = ctxt;
        return NULL;
    }

    // trailing unexpected tokens are treated as error
    if (ctxt.tokensIndex < ctxt.tokensLength) {
        const token_t* token = ctxt.tokens[ctxt.tokensIndex];
        ctxt.error = EINVAL;
        ctxt.errorPos = token->start;
        free_ast(root);
        root = NULL;
    }
    if (output)
        *output = ctxt;
    return root;
}

void free_ast(node_t* node)
{
    if (!node) {
        errno = EFAULT;
        return;
    }
    switch (node->nodeKind) {
    case ND_SIMPLE:
        free(node->kind.command.simpleCommand.words);
        free(node->kind.command.simpleCommand.redirs);
        break;
    case ND_PIPE:
        for (size_t i = 0; i < node->kind.pipe.elementsNumber; i++)
            free_ast(node->kind.pipe.elements[i]);
        free(node->kind.pipe.elements);
        free(node->kind.pipe.pipeStderr);
        break;
    case ND_ANDOR:
        for (size_t i = 0; i < node->kind.andor.elementsNumber; i++)
            free_ast(node->kind.andor.elements[i]);
        free(node->kind.andor.elements);
        free(node->kind.andor.operators);
        break;
    case ND_LIST:
        for (size_t i = 0; i < node->kind.list.elementsNumber; i++)
            free_ast(node->kind.list.elements[i]);
        free(node->kind.list.elements);
        break;
    case ND_SUBSHELL:
        free_ast(node->kind.subshell.body);
        free(node->kind.subshell.trail);
        break;
    }
    free(node);
}

static node_t* parse_subshell(parse_context_t* ctxt)
{
    if (!ctxt) {
        errno = EFAULT;
        return NULL;
    }

    const token_t* token = current(ctxt);
    if (!token || token->type != TOK_OPERATOR || token->kind.operatorType != OP_LEFT_PARENTHESIS) {
        return NULL;
    }

    advance(ctxt);

    node_t* body = parse_list(ctxt);
    if (!body) {
        return NULL;
    }

    token = advance(ctxt);
    if (!token || token->type != TOK_OPERATOR || token->kind.operatorType != OP_RIGHT_PARENTHESIS) {
        errno = EINVAL;
        goto fail;
    }

    node_t* subshellNode = node_new(ND_SUBSHELL);
    if (!subshellNode) {
        errno = ENOMEM;
        goto fail;
    }

    subshellNode->kind.subshell.body = body;
    subshellNode->startPos = body->startPos;
    subshellNode->endPos = token->end;

    redir_t* trail = NULL;
    size_t trailLength = 0;
    size_t trailCapacity = 0;

    while (ctxt->tokensIndex < ctxt->tokensLength) {
        token = current(ctxt);
        if (token->type != TOK_OPERATOR || !operator_is_redir(token->kind.operatorType)) {
            break;
        }

        advance(ctxt);

        const token_t* redirTarget = current(ctxt);
        if (!token_is_word(redirTarget)) {
            errno = EINVAL;
            goto fail;
        }
        advance(ctxt);

        if (trailLength == trailCapacity) {
            size_t newCapacity = trailCapacity ? trailCapacity * 2 : 2;

            redir_t* tmp = (redir_t*)realloc(trail, newCapacity * sizeof(*trail));
            if (!tmp) {
                errno = ENOMEM;
                goto fail;
            }

            trail = tmp;
            trailCapacity = newCapacity;
        }
        trail[trailLength++] = (redir_t) { .fileDescriptor = -1,
            .operatorType = token->kind.operatorType,
            .redirTarget = redirTarget,
            .heredocIsQuoted = (token->kind.operatorType == OP_DOUBLE_LOWER_THAN
                    ? token_has_any_quote(redirTarget)
                    : false) };
    }
    subshellNode->kind.subshell.trail = trail;
    subshellNode->kind.subshell.trailLength = trailLength;
    trail = NULL;
    return subshellNode;

fail:
    set_error(ctxt, errno, token ? token->start : (body->endPos));
    if (trail) {
        free(trail);
    }
    free_ast(body);
    return NULL;
}

static node_t* parse_command(parse_context_t* ctxt)
{
    int prev_err = ctxt->error;
    node_t* subshell = parse_subshell(ctxt);
    if (subshell) {
        return subshell;
    }
    if (ctxt->error && ctxt->error != prev_err) {
        return NULL;
    }
    return parse_simplecommand(ctxt);
}
