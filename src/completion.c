#define _GNU_SOURCE
#include "completion.h"
#include <dirent.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <readline/chardefs.h>
#include <readline/history.h>
#include <readline/readline.h>
#include <readline/rlstdc.h>

static struct
{
    const char* text;
    size_t textLength;
    char** directories;
    size_t directoriesLength;
    size_t directoriesIndex;
    DIR* currentDirectory;
} generator;

char* builtinFunctionNames[] = { "exit", "echo", "pwd", "cd", "type", NULL };

static char* builtins_generator(const char* text, int state)
{
    static size_t listIndex, textLenght;
    char* name;
    if (state == 0) {
        listIndex = 0;
        textLenght = strlen(text);
    }

    while ((name = builtinFunctionNames[listIndex++])) {
        if (strncmp(name, text, textLenght) == 0) {
            return strdup(name);
        }
    }

    return NULL;
}

static int is_exe_file(const char* dir, const char* name)
{
    char* fullPath;

    if (asprintf(&fullPath, "%s/%s", dir, name) < 0) {
        return 0;
    }

    struct stat fileStatus;

    int ok = (stat(fullPath, &fileStatus) == 0) && S_ISREG(fileStatus.st_mode) && (access(fullPath, X_OK) == 0);
    free(fullPath);
    return ok;
}

static char** split_path(const char* path, size_t* numOfParts)
{
    if (!path) {
        path = "";
    }
    char* dup = strdup(path);
    if (!dup) {
        return NULL;
    }

    size_t capacity = 8;
    size_t i = 0;

    char** out = (char**)calloc(capacity, sizeof(*out));
    if (!out) {
        free(dup);
        return NULL;
    }

    char* s = dup;
    char* token;
    while ((token = strsep(&s, ":")) != NULL) {
        if (i == capacity) {
            capacity *= 2;
            char** tmp = (char**)realloc(out, capacity * sizeof(*out));
            if (!tmp) {
                free(out);
                free(dup);
                return NULL;
            }
            out = tmp;
        }
        out[i++] = strdup(*token ? token : ".");
    }
    free(dup);
    *numOfParts = i;
    return out;
}

static void generator_state_init(void)
{
    generator.directories = NULL;
    generator.directoriesLength = 0;
    generator.directoriesIndex = 0;
    generator.currentDirectory = NULL;
}

static void generator_state_reset(void)
{
    if (generator.currentDirectory) {
        closedir(generator.currentDirectory);
        generator.currentDirectory = NULL;
    }

    for (size_t i = 0; i < generator.directoriesLength; i++) {
        free(generator.directories[i]);
    }

    free(generator.directories);
    generator.directories = NULL;
    generator.directoriesLength = 0;
    generator.directoriesIndex = 0;
    generator.text = NULL;
    generator.textLength = 0;
}

static char* path_exes_generator(const char* text, int state)
{
    if (state == 0) {
        generator_state_init();
        generator.text = text;
        generator.textLength = strlen(text);
        generator.directories = split_path(getenv("PATH"), &generator.directoriesLength);
    }

    struct dirent* directoryEntry;
    while (1) {
        if (!generator.currentDirectory) {
            if (generator.directoriesIndex >= generator.directoriesLength) {
                generator_state_reset();
                return NULL;
            }
            generator.currentDirectory = opendir(generator.directories[generator.directoriesIndex]);
            if (!generator.currentDirectory) {
                generator.directoriesIndex++;
                continue;
            }
        }
        while ((directoryEntry = readdir(generator.currentDirectory)) != NULL) {
            const char* name = directoryEntry->d_name;
            if (name[0] == '.') { // is dotfile
                continue;
            }
            if (generator.textLength && strncmp(name, generator.text, generator.textLength) != 0) {
                continue;
            }
            if (!is_exe_file(generator.directories[generator.directoriesIndex], name)) {
                continue;
            }
            return strdup(name);
        }
        closedir(generator.currentDirectory);
        generator.currentDirectory = NULL;
        generator.directoriesIndex++;
    }
}

static char** merge_matches_arrays(char** a, char** b)
{
    size_t aLength = 0, bLength = 0;
    while (a[aLength]) {
        aLength++;
    }
    while (b[bLength]) {
        bLength++;
    }

    char** output = (char**)calloc(aLength + bLength + 1, sizeof(char*));
    if (!output) {
        return NULL;
    }

    int outputLength = 0;

    for (size_t i = 0; i < aLength; i++) {
        output[outputLength++] = a[i];
    }
    for (size_t i = 0; i < bLength; i++) {
        output[outputLength++] = b[i];
    }
    output[outputLength] = NULL;

    return output;
}

static char** merge_matches(const char* text)
{
    char** builtinMatches = rl_completion_matches(text, builtins_generator);
    char** pathMatches = rl_completion_matches(text, path_exes_generator);

    if (!builtinMatches) {
        return pathMatches;
    }
    if (!pathMatches) {
        return builtinMatches;
    }

    char** merged_array = merge_matches_arrays(builtinMatches, pathMatches);
    free(builtinMatches);
    free(pathMatches);
    return merged_array;
}

char** completion(const char* text, int start, int end)
{
    if (start != 0 && end) {
        return NULL;
    }
    rl_attempted_completion_over = 1;
    rl_completion_append_character = ' ';

    return merge_matches(text);
}
