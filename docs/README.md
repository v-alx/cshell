# cshell

Small shell built in C for learning purposes. 


https://github.com/user-attachments/assets/fec88be8-95c8-4788-890f-fbaeea46e784


## What it does
- Runs external commands resolved via `$PATH`.
- Provides builtins: `exit`, `echo`, `pwd`, `cd`, `type`, `history`.
- Supports pipelines (including `|&`), `&&`/`||`, `;`, subshells, and `<`, `>`, `>>` redirections.
- Uses Readline for prompt editing, history, and simple command completion.

## How it works
- Tokenizer splits input into words/operators, honoring quotes and backslash escapes.
- Parser builds an AST for simple commands, pipelines, and/or chains, lists, and subshells.
- Executor walks the AST, applies redirections, runs builtins in-process when possible, and uses fork/exec for external commands and pipelines.

## Download
```sh
git clone https://github.com/v-alx/cshell.git
cd cshell
```

## Build
Dependencies: C23-capable compiler, CMake, Ninja, and GNU Readline headers.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

## Run
```sh
./build/cshell
```

There is also a script included under `/scripts/run.sh` that does all this automatically, and a `/scripts/showcase.sh` that runs a little demo of the shell.

## Notes
- No variable/glob expansion, heredoc execution, or job control yet.
