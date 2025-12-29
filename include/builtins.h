#pragma once
#include <stdbool.h>
#include <stdlib.h>

typedef int (*builtin_fn_t)(size_t argc, char *const argv[]);

typedef struct {
    bool found;
    int  status;
    bool should_exit;
} builtin_result_t;

builtin_result_t exec_builtin(char *const argv[]);
