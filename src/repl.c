#define _GNU_SOURCE
#define _POSIX_C_SOURCE 200809L

#include "repl.h"
#include "completion.h"
#include "exec.h"

#include <stdlib.h>

#include <readline/chardefs.h>
#include <readline/history.h>
#include <readline/readline.h>
#include <readline/rlstdc.h>

static volatile sig_atomic_t repl_running = 0;
static volatile sig_atomic_t got_sigint = 0;

static void sigint_handler(int signo)
{
    (void)signo;
    got_sigint = 1;
}

bool repl_init(void)
{
    struct sigaction sa;
    sa.sa_handler = sigint_handler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;

    if (sigaction(SIGINT, &sa, NULL) == -1) {
        perror("sigaction call failed");
        return false;
    }

    repl_running = 1;
    return true;
}

void repl_stop(void)
{
    repl_running = 0;
}

void repl_cleanup(void)
{
    struct sigaction sa;
    sa.sa_handler = SIG_DFL;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;
    sigaction(SIGINT, &sa, NULL);
}

void repl_run(void)
{
    using_history();

    char* fullHistoryPath = NULL;
    if ((fullHistoryPath = getenv("HISTFILE")) != NULL) {
        read_history(fullHistoryPath);
        stifle_history(1000);
    }

    char* default_prompt;
    // the HOSTNAME environment variable is set by default for Bash. If running from another shell
    // it will show up as null unless manually exported before running (or set in rc file).
    const char* user = getenv("USER");
    const char* host = getenv("HOSTNAME");
    if (asprintf(&default_prompt, "[%s@%s]> ", user ? user : "unknown", host ? host : "unknown") == -1) {
        exit(EXIT_FAILURE);
    }

    rl_basic_word_break_characters = " \t\n\"'`@$><=;|&{(";
    rl_attempted_completion_function = completion;

    char* buffer = NULL;
    while (repl_running) {
        buffer = readline(default_prompt);
        if (buffer) {
            if (*buffer != '\0') {
                add_history(buffer);
                if (fullHistoryPath) {
                    write_history(fullHistoryPath);
                }
            }
            (void)process_line(buffer);
        } else {
            if (fullHistoryPath) {
                history_truncate_file(fullHistoryPath, 1000);
            }
            free(buffer);
            repl_stop();
            break;
        }
        free(buffer);
    }
    free(default_prompt);
}
