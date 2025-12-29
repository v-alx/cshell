#include "exec.h"
#include "builtins.h"
#include "parser.h"

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static int expand_word(char** arg, const quote_state_t q);

void free_argv(char** argv)
{
    if (!argv) {
        return;
    }
    for (int i = 0; argv[i]; i++) {
        free(argv[i]);
    }
    free(argv);
}

int build_argv(const token_t* const* tokens, size_t tokensLength, char*** argv)
{
    *argv = (char**)calloc(tokensLength + 1, sizeof(char*));
    if (!*argv) {
        return EXIT_FAILURE;
    }
    for (size_t i = 0; i < tokensLength; i++) {
        (*argv)[i] = token_join_text(tokens[i]);
        if (!(*argv)[i]) {
            free_argv((*argv));
            return EXIT_FAILURE;
        }
        if (expand_word(&(*argv)[i], tokens[i]->kind.word.segments[0].quoteState) == EXIT_FAILURE) {
            perror("expand fail");
            free_argv((*argv));
            return EXIT_FAILURE;
        }
    }
    return EXIT_SUCCESS;
}

static int open_for_redir(operator_kind_t operatorType, const char* path)
{
    switch (operatorType) {
    case OP_LOWER_THAN:
        return open(path, O_RDONLY);
    case OP_GREATER_THAN:
        return open(path, O_CREAT | O_WRONLY | O_TRUNC, 0644);
    case OP_DOUBLE_GREATER_THAN:
        return open(path, O_CREAT | O_WRONLY | O_APPEND, 0644);
    default:
        errno = ENOTSUP;
        return -1;
    }
}

static int apply_redirs(const redir_t* r, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        char* path = token_join_text(r[i].redirTarget);
        if (!path) {
            return EXIT_FAILURE;
        }

        int fd = open_for_redir(r[i].operatorType, path);
        free(path);

        if (fd < 0) {
            return EXIT_FAILURE;
        }

        int target = r[i].fileDescriptor;
        if (target < 0) {
            target = (r[i].operatorType == OP_LOWER_THAN) ? STDIN_FILENO : STDOUT_FILENO;
        }

        if (dup2(fd, target) == -1) {
            close(fd);
            return EXIT_FAILURE;
        }
        if (fd != target) {
            close(fd);
        }
    }
    return EXIT_SUCCESS;
}

static int expand_word(char** arg, const quote_state_t q)
{
    if (!arg || !*arg) {
        return EXIT_SUCCESS;
    }
    if ((*arg)[0] == '~' && q == Q_NOQUOTE) {
        const char* home = getenv("HOME");
        if (!home || !*home) {
            return EXIT_SUCCESS;
        }
        const char* rest = (*arg) + 1;
        size_t need = strlen(home) + strlen(rest) + 1;
        char* out = malloc(need);
        if (!out) {
            return EXIT_FAILURE;
        }
        strcpy(out, home);
        strcat(out, rest);
        free(*arg);
        *arg = out;
    }
    return EXIT_SUCCESS;
}

static int exec_node(node_t* n);
static int exec_simple(const simple_command_t* sc, bool inChild);
static int exec_pipeline(const node_t* pipe);
static int exec_andor(const node_t* andor);
static int exec_list(const node_t* list);
static int exec_subshell(const node_t* sub);

static int is_parent_builtin(const char* name)
{
    if (!name)
        return 0;
    return strcmp(name, "cd") == 0 || strcmp(name, "exit") == 0
        || strcmp(name, "echo") == 0 || strcmp(name, "type") == 0
        || strcmp(name, "pwd") == 0 || strcmp(name, "history") == 0;
}

static int exec_simple(const simple_command_t* sc, bool inChild)
{
    char** argv = NULL;
    if (build_argv(sc->words, sc->wordsLength, &argv) == EXIT_FAILURE || !argv || !argv[0]) {
        free_argv(argv);
        return EXIT_FAILURE;
    }

    // builtins
    if (is_parent_builtin(argv[0])) {
        int saved_in = -1;
        int saved_out = -1;
        int saved_err = -1;

        if (sc->redirsLength > 0) {
            for (size_t i = 0; i < sc->redirsLength; i++) {
                int fileDescriptor = sc->redirs[i].fileDescriptor;
                operator_kind_t operator = sc->redirs[i].operatorType;
                int implied = (fileDescriptor < 0)
                    ? ((operator == OP_LOWER_THAN) ? STDIN_FILENO : STDOUT_FILENO)
                    : fileDescriptor;

                if (implied == STDIN_FILENO && saved_in == -1) {
                    saved_in = dup(STDIN_FILENO);
                }
                if (implied == STDOUT_FILENO && saved_out == -1) {
                    saved_out = dup(STDOUT_FILENO);
                }
                if (implied == STDERR_FILENO && saved_err == -1) {
                    saved_err = dup(STDERR_FILENO);
                }
            }
            fflush(NULL);

            if (apply_redirs(sc->redirs, sc->redirsLength) == EXIT_FAILURE) {
                perror("redirection");
                if (saved_in != -1) {
                    dup2(saved_in, STDIN_FILENO);
                    close(saved_in);
                }
                if (saved_out != -1) {
                    dup2(saved_out, STDOUT_FILENO);
                    close(saved_out);
                }
                if (saved_err != -1) {
                    dup2(saved_err, STDERR_FILENO);
                    close(saved_err);
                }
                free_argv(argv);
                return EXIT_FAILURE;
            }
        }

        builtin_result_t res = exec_builtin(argv);

        // restore redirection
        fflush(NULL);
        if (saved_in != -1) {
            dup2(saved_in, STDIN_FILENO);
            close(saved_in);
        }
        if (saved_out != -1) {
            dup2(saved_out, STDOUT_FILENO);
            close(saved_out);
        }
        if (saved_err != -1) {
            dup2(saved_err, STDERR_FILENO);
            close(saved_err);
        }

        if (res.found) {
            if (res.should_exit) {
                free_argv(argv);
                exit(res.status);
            }
            free_argv(argv);
            return res.status;
        }
    }

    // path binaries
    if (inChild) {
        execvp(argv[0], argv);
        int err = errno;
        if (err == ENOENT) {
            fprintf(stderr, "%s: command not found\n", argv[0]);
            return 127;
        }
        if (err == EACCES) {
            fprintf(stderr, "%s: permission denied\n", argv[0]);
            return 126;
        } else {
            perror("execvp");
            return EXIT_FAILURE;
        }
    }

    pid_t pid = fork();
    if (pid == -1) {
        perror("fork");
        free_argv(argv);
        return EXIT_FAILURE;
    }
    if (pid == 0) {
        fflush(NULL);
        if (sc->redirsLength > 0) {
            if (apply_redirs(sc->redirs, sc->redirsLength) == EXIT_FAILURE) {
                perror("redirection");
                _exit(EXIT_FAILURE);
            }
        }
        execvp(argv[0], argv);
        int err = errno;
        if (err == ENOENT) {
            fprintf(stderr, "%s: command not found\n", argv[0]);
            _exit(127);
        }
        if (err == EACCES) {
            fprintf(stderr, "%s: permission denied\n", argv[0]);
            _exit(126);
        } else {
            perror("execvp");
            _exit(EXIT_FAILURE);
        }
    }
    int status = 0;
    if (waitpid(pid, &status, 0) == -1) {
        perror("waitpid");
        free_argv(argv);
        return EXIT_FAILURE;
    }
    free_argv(argv);

    if (WIFEXITED(status)) {
        return WEXITSTATUS(status);
    }
    return EXIT_SUCCESS;
}

static int exec_pipeline(const node_t* node)
{
    size_t commandsNumber = node->kind.pipe.elementsNumber;
    if (commandsNumber <= 0) {
        return EXIT_SUCCESS;
    }

    int previousInFileDescriptor = -1;

    enum { in = 0,
        out = 1 };
    int pipeFileDescriptors[2] = { -1, -1 };

    pid_t pgid = 0;
    pid_t* pids = (pid_t*)calloc(commandsNumber, sizeof(*pids));
    if (!pids) {
        perror("calloc pids in pipeline execution");
        goto fail;
    }

    for (size_t i = 0; i < commandsNumber; i++) {
        if (i < commandsNumber - 1) {
            if (pipe(pipeFileDescriptors) < 0) {
                perror("pipe syscall");
                goto fail;
            }
        } else {
            pipeFileDescriptors[in] = pipeFileDescriptors[out] = -1;
        }

        pid_t pid = fork();
        if (pid < 0) {
            perror("fork");
            goto fail;
        }
        if (pid == 0) {
            bool inChild = true;
            if (!pgid) {
                pgid = getpid();
            }
            if (setpgid(0, pgid) < 0) {
                perror("Failed to set process group ID in child");
                _exit(EXIT_FAILURE);
            }
            // if not in first stage -> hook stdin to previous read
            if (previousInFileDescriptor != -1) {
                if (dup2(previousInFileDescriptor, STDIN_FILENO) < 0) {
                    perror("dup2 stdin");
                    _exit(EXIT_FAILURE);
                }
            }
            bool merge_stderr = (node->kind.pipe.pipeStderr && i + 1 < commandsNumber)
                ? node->kind.pipe.pipeStderr[i + 1]
                : false;

            // if not in last stage -> hook stdout to pipe's write end
            if (i < commandsNumber - 1) {
                if (dup2(pipeFileDescriptors[out], STDOUT_FILENO) < 0) {
                    perror("dup2 stdout");
                    _exit(EXIT_FAILURE);
                }
                if (merge_stderr) {
                    if (dup2(pipeFileDescriptors[out], STDERR_FILENO) < 0) {
                        perror("dup2 stderr");
                        _exit(EXIT_FAILURE);
                    }
                }
            }

            if (previousInFileDescriptor != -1) {
                close(previousInFileDescriptor);
            }
            if (i < commandsNumber - 1) {
                close(pipeFileDescriptors[in]);
                close(pipeFileDescriptors[out]);
            }

            int status = exec_simple(&node->kind.pipe.elements[i]->kind.command.simpleCommand, inChild);
            _exit(status);
        }

        if (!pgid) {
            pgid = pid;
        }

        if (setpgid(pid, pgid) < 0) {
            perror("Failed to set process group ID in parrent");
            goto fail;
        }

        pids[i] = pid;

        if (previousInFileDescriptor != -1) {
            close(previousInFileDescriptor);
        }

        if (i < commandsNumber - 1) {
            close(pipeFileDescriptors[out]);
            previousInFileDescriptor = pipeFileDescriptors[in];
        } else {
            previousInFileDescriptor = -1;
        }
    }
    int lastStatus = 0;
    for (size_t i = 0; i < commandsNumber; i++) {
        int status;
        if (waitpid(pids[i], &status, 0) == -1) {
            perror("waitpid");
            goto fail;
        }
        if (i == commandsNumber - 1) {
            lastStatus = status;
        }
    }
    free(pids);

    return WIFEXITED(lastStatus) ? WEXITSTATUS(lastStatus)
                                 : (WIFSIGNALED(lastStatus) ? 128 + WTERMSIG(lastStatus) : 1);
fail:
    if (previousInFileDescriptor >= 0) {
        close(previousInFileDescriptor);
    }
    if (pipeFileDescriptors[out] >= 0) {
        close(pipeFileDescriptors[out]);
    }
    if (pipeFileDescriptors[in] >= 0) {
        close(pipeFileDescriptors[in]);
    }
    free(pids);
    return EXIT_FAILURE;
}

static int exec_andor(const node_t* node)
{
    int status = exec_node(node->kind.andor.elements[0]);
    for (size_t i = 1; i < node->kind.andor.elementsNumber; i++) {
        andor_op_t op = node->kind.andor.operators[i - 1];
        if ((op == AO_AND && status != 0) || (op == AO_OR && status == 0)) {
            continue;
        }
        status = exec_node(node->kind.andor.elements[i]);
    }
    return status;
}

static int exec_list(const node_t* node)
{
    int status = 0;
    for (size_t i = 0; i < node->kind.list.elementsNumber; i++) {
        status = exec_node(node->kind.list.elements[i]);
    }
    return status;
}

static int exec_subshell(const node_t* node)
{
    pid_t pid = fork();
    if (pid < 0) {
        perror("fork");
        return EXIT_FAILURE;
    }
    if (pid == 0) {
        fflush(NULL);
        if (node->kind.subshell.trailLength > 0) {
            if (apply_redirs(node->kind.subshell.trail, node->kind.subshell.trailLength) == EXIT_FAILURE) {
                perror("redirection");
                _exit(EXIT_FAILURE);
            }
        }
        int status = exec_node(node->kind.subshell.body);
        _exit(status);
    }

    int status = 0;
    if (waitpid(pid, &status, 0) == -1) {
        perror("waitpid");
        return EXIT_FAILURE;
    }
    if (WIFEXITED(status)) {
        return WEXITSTATUS(status);
    }
    return EXIT_SUCCESS;
}

int process_line(const char* line)
{
    token_vector_t tokenvector = { 0 };
    if (tokenize(line, &tokenvector) == EXIT_FAILURE) {
        perror("tokenize in execution phase");
        tokens_free(tokenvector.tokens, tokenvector.tokensLength);
        return EXIT_FAILURE;
    }

    parse_context_t ctxt = { .tokens = (const token_t* const*)tokenvector.tokens,
        .tokensLength = tokenvector.tokensLength,
        .tokensIndex = 0,
        .error = 0,
        .errorPos = 0 };

    node_t* root = parse_line(&tokenvector, &ctxt);
    if (!root) {
        // print parse error function helper
        tokens_free(tokenvector.tokens, tokenvector.tokensLength);
        return EXIT_FAILURE;
    }

    int status = exec_node(root);

    free_ast(root);
    tokens_free(tokenvector.tokens, tokenvector.tokensLength);
    return status;
}

static int exec_node(node_t* node)
{
    switch (node->nodeKind) {
    case ND_SIMPLE:
        return exec_simple(&node->kind.command.simpleCommand, false);
    case ND_PIPE:
        return exec_pipeline(node);
    case ND_ANDOR:
        return exec_andor(node);
    case ND_LIST:
        return exec_list(node);
    case ND_SUBSHELL:
        return exec_subshell(node);
    default:
        return EXIT_FAILURE;
    }
}
