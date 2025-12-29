#include "builtins.h"
#include <errno.h>
#include <limits.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <readline/history.h>

static int builtin_exit(size_t argc, char* const argv[]);
static int builtin_echo(size_t argc, char* const argv[]);
static int builtin_type(size_t argc, char* const argv[]);
static int builtin_pwd(size_t argc, char* const argv[]);
static int builtin_cd(size_t argc, char* const argv[]);
static int builtin_history(size_t argc, char* const argv[]);
static char* find_in_path(const char* name);
static bool is_a_builtin(const char* name);

static struct
{
    const char* name;
    builtin_fn_t fn;
} builtin_table[] = { { "exit", builtin_exit },
    { "echo", builtin_echo },
    { "type", builtin_type },
    { "pwd", builtin_pwd },
    { "cd", builtin_cd },
    { "history", builtin_history },
    { NULL, NULL } };

static int builtin_exit(size_t argc, char* const argv[])
{
    if (argc >= 2 && argv[1]) {
        char* end = NULL;
        errno = 0;
        long v = strtol(argv[1], &end, 10);
        if (end == argv[1] || *end != '\0' || errno == ERANGE) {
            fprintf(stderr, "exit: numeric argument required: %s\n", argv[1]);
            return 2;
        }
        return (int)(v & 0xFF);
    }
    return EXIT_SUCCESS;
}

static int builtin_echo(size_t argc, char* const argv[])
{
    if (argc < 2) {
        fputs("\n", stdout);
        return EXIT_SUCCESS;
    }
    for (size_t i = 1; i < argc; i++) {
        if (i > 1) {
            fputs(" ", stdout);
        }
        fputs(argv[i], stdout);
    }
    fputs("\n", stdout);
    return EXIT_SUCCESS;
}

static int builtin_type(size_t argc, char* const argv[])
{
    if (argc < 2) {
        fputs("Usage: type [executable name].\n", stderr);
        return EXIT_FAILURE;
    }
    char* path = find_in_path(argv[1]);
    if (is_a_builtin(argv[1]) == true) {
        printf("%s is a shell builtin\n", argv[1]);
    } else if (path) {
        printf("%s is %s\n", argv[1], path);
    } else {
        printf("%s: not found\n", argv[1]);
    }
    free(path);
    return EXIT_SUCCESS;
}

static int builtin_pwd(size_t argc, char* const argv[])
{
    char cwd[PATH_MAX];
    if (getcwd(cwd, sizeof(cwd)) != NULL) {
        printf("%s\n", cwd);
        return EXIT_SUCCESS;
    }
    fputs("Failed to get current working directory.\n", stderr);
    return EXIT_FAILURE;
}

static int builtin_cd(size_t argc, char* const argv[])
{
    const char* directory = (argc > 1) ? argv[1] : getenv("HOME");
    if (!directory) {
        fputs("cd: HOME not set.\n", stderr);
        return EXIT_FAILURE;
    }
    if (chdir(directory) == 0) {
        return EXIT_SUCCESS;
    }
    fprintf(stderr, "cd: %s: no such file or directory.\n", directory);
    return EXIT_FAILURE;
}

static int builtin_history(size_t argc, char* const argv[])
{
    int exit_code = EXIT_SUCCESS;

    HISTORY_STATE* state = history_get_history_state();
    if (!state) {
        printf("\n");
        return EXIT_SUCCESS;
    }
    int i = 0;
    if (argv[1]) {
        if (argv[2]) {
            int last_append_n = 0;
            int n = history_length + 1 - history_base;

            // history -r <path_to_file>
            if (strcmp(argv[1], "-r") == 0) {
                FILE* filePassed = fopen(argv[2], "r");
                if (!filePassed) {
                    exit_code = EXIT_FAILURE;
                    goto exit;
                }
                char* line = NULL;
                size_t len = 0;
                ssize_t read = 0;
                while ((read = getline(&line, &len, filePassed)) != -1) {
                    line[strcspn(line, "\n\r")] = 0;
                    add_history(line);
                }
                fclose(filePassed);
                if (line) {
                    free(line);
                }
            } else if (strcmp(argv[1], "-w") == 0) { // history -w <file>
                write_history(argv[2]);
            } else if (strcmp(argv[1], "-a") == 0) { // history -w <file>
                append_history(n - last_append_n, argv[2]);
                last_append_n = n;
            }
        } else if (atoi(argv[1]) > state->length) { // history <number_of_lines>
            printf("\n");
        }
        i = state->length - atoi(argv[1]);
    }
    for (; i < state->length; i++) {
        printf("    %d  %s\n", i + 1, state->entries[i]->line);
    }
exit:
    free(state);
    return exit_code;
}

static char* find_in_path(const char* name)
{
    const char* path = getenv("PATH");
    if (!path) {
        path = "/bin:/usr/bin";
    }
    size_t pathLen = strlen(path);
    char* buffer = malloc(pathLen + strlen(name) + 3);
    if (!buffer) {
        return NULL;
    }
    const char* p = path;
    while (1) {
        const char* colon = strchr(p, ':');
        size_t dirlen = colon ? (size_t)(colon - p) : strlen(p);

        if (dirlen == 0) {
            if (snprintf(buffer, pathLen + strlen(name) + 3, "./%s", name) < 0) {
                free(buffer);
                return NULL;
            }
        } else {
            memcpy(buffer, p, dirlen);
            buffer[dirlen] = '\0';
            size_t n = dirlen;
            buffer[n++] = '/';
            strcpy(buffer + n, name);
        }

        // https://linux.die.net/man/2/access
        if (access(buffer, X_OK) == 0) {
            return buffer;
        }
        if (!colon) {
            break;
        }
        p = colon + 1;
    }
    free(buffer);
    return NULL;
}

static bool is_a_builtin(const char* name)
{
    if (!name) {
        return false;
    }
    for (size_t i = 0; builtin_table[i].name; i++) {
        if (strcmp(builtin_table[i].name, name) == 0) {
            return true;
        }
    }
    return false;
}

builtin_result_t exec_builtin(char* const argv[])
{
    builtin_result_t res = { .found = false, .status = 0, .should_exit = false };

    if (!argv || !argv[0]) {
        return res;
    }

    char first = argv[0][0];
    for (size_t i = 0; builtin_table[i].name; i++) {
        const char* n = builtin_table[i].name;
        if (n[0] != first) {
            continue;
        }
        if (strcmp(n, argv[0]) == 0) {
            res.found = true;
            size_t argc = 0;
            while (argv[argc]) {
                ++argc;
            }
            int status = builtin_table[i].fn(argc, argv);
            res.status = status;
            if (strcmp(n, "exit") == 0) {
                res.should_exit = true;
            }
            return res;
        }
    }
    return res;
}
