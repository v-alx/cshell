#pragma once
#include <stdbool.h>

bool repl_init(void);
void repl_stop(void);
void repl_cleanup(void);
void repl_run(void);
