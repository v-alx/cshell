#define _POSIX_C_SOURCE 200809L
#include "repl.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main() {
    setbuf(stdout, NULL); // remove buffering for stdout
    if (!repl_init())
        return EXIT_FAILURE;

    repl_run();
    repl_cleanup();

    return EXIT_SUCCESS;
}
