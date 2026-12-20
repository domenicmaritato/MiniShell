# MiniShell

A lightweight Unix-style command-line shell written in C. It implements foreground command execution, chained pipelines, input/output redirection, built-in commands, and synchronous child-process management using POSIX system calls.

## Features

- Execute programs available on the system's `PATH` or by explicit path.
- Chain multiple commands with `|` using anonymous pipes.
- Redirect standard input and output with `<`, `>`, and `>>`.
- Parse single and double quotes, backslash escapes, and operators without surrounding spaces.
- Run built-ins: `cd`, `pwd`, `exit`, and `help`.
- Reap every direct child process using `waitpid()`.
- Preserve the shell when a foreground command receives Ctrl+C.
- Report malformed commands, failed executions, and redirection errors.
- Run interactively, read commands line by line from standard input, or execute a single pipeline with `-c`.

## Build and run

Requires a POSIX environment (Linux, macOS, or Windows Subsystem for Linux), a C11 compiler, and Make. Python 3 is required only for the tests.

From the project directory:

```sh
make
./minishell
```

On Windows, open your WSL terminal and run the same commands there. The Windows Command Prompt does not support the POSIX process APIs used by this project. Build from the extracted directory, not from within the ZIP archive.

Examples:

```text
minishell$ echo hello
hello
minishell$ pwd
minishell$ ls | grep .c
minishell$ printf 'apple\nbanana\n' | grep banana | wc -l
1
minishell$ echo first > notes.txt
minishell$ echo second >> notes.txt
minishell$ cat < notes.txt
first
second
minishell$ cd src
minishell$ exit
```

(The output of `pwd` and `ls` depends on the current directory.)

To run a single command without the interactive prompt:

```sh
./minishell -c "echo hello | wc -w"
```

To run the automated integration tests:

```sh
make test
```

To remove generated binaries and object files:

```sh
make clean
```

## Implementation

| File | Responsibility |
| --- | --- |
| `src/main.c` | Prompt, command-reading loop, signal interruptions, exit status |
| `src/parser.c` | Tokenization, quote handling, input validation, command and pipeline structures |
| `src/executor.c` | Built-ins, process creation, pipe management, I/O redirection, child reaping |
| `src/shell.h` | Shared structs and public function declarations |
| `tests/test_shell.py` | Automated integration tests |

### Command lifecycle

1. **Parse:** The lexer splits input into words and operators. The parser builds a list of commands, each containing a NULL-terminated argument vector and ordered redirections. Malformed input is rejected before any process is created.
2. **Fork:** For an external command or pipeline, the shell creates child processes with `fork()`. A single built-in runs in the parent process so changes such as `cd` persist.
3. **Connect:** `pipe()` creates unidirectional channels between adjacent commands. In each child, `dup2()` connects the appropriate pipe ends to standard input or output.
4. **Redirect:** `open()` and `dup2()` apply explicit redirections after the pipe connections. Unused file descriptors are closed in both parent and child.
5. **Execute:** Each child executes the command with `execvp()` or runs a pipeline built-in. If execution fails, the child reports an error and exits without re-entering the shell loop.
6. **Reap:** Once all pipeline stages have started, the parent calls `waitpid()` for every child, retrying interrupted waits. The last stage's exit status becomes the pipeline status.

All pipeline stages must be started before waiting: otherwise a producer can fill its pipe buffer before a consumer exists. Closing unused pipe write ends enables readers to observe EOF when the producer finishes.

### Exit statuses

| Condition | Status |
| --- | --- |
| Successful command | 0 |
| General execution or redirection error | 1 |
| Syntax or built-in usage error | 2 |
| Program exists but cannot be executed | 126 |
| Program not found | 127 |
| Child terminated by a signal | 128 + signal number |

A pipeline returns the status of its final stage. `exit` without an argument returns the last command's status.

## Scope and limitations

This is an educational shell, not a replacement for Bash. It supports one foreground pipeline per input line. It does not implement background jobs, process-group job control, environment-variable expansion, globbing, command substitution, here-documents, conditional operators, stderr redirection, history, or line editing. Built-ins inside a pipeline run in separate children and do not change the parent shell. Terminal interrupt handling assumes all foreground stages share the shell's foreground process group. Tests use standard Unix utilities such as `grep`, `wc`, `yes`, and `ps`.

## Project study guide

- Explain why `fork()` must precede `execvp()` for external commands.
- Trace the file descriptors in `echo hello | grep hello | wc -l`.
- Explain why a standalone `cd` must run in the parent.
- Explain how waiting for all children prevents zombies, including failed executions.
- Describe how the tests check malformed input, large pipelines, failed executions, and signal handling.
