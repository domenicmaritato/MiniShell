# MiniShell

A basic Unix-style shell written in C that explores process
management, inter-process communication, and file descriptors.

## Features

- Execute external commands using fork() and execvp()
- Chain commands together using pipes
- Support input and output redirection (<, >, >>)
- Built-in commands: cd, pwd, exit, and help
- Handle quoted arguments and escape characters
- Reap child processes using waitpid() to prevent zombie processes
- Handle Ctrl+C without terminating the shell
- Error handling for invalid commands and failed executions

## Implementation

The project is split into three main components:

- `main.c` - Handles the shell's command loop and user input.
- `parser.c` - Parses commands, arguments, pipes, and redirection operators.
- `executor.c` - Handles process creation, command execution, file descriptors, and built-in commands.

External commands run in child processes created with `fork()`.
Pipelines are implemented using `pipe()` and `dup2()` to connect
the output of one process to the input of another. The parent
process waits for each child using `waitpid()`.

## Running the Shell

Requires Linux, macOS, or WSL on Windows.

```sh
make
./minishell
```

## Example Commands

```sh
ls
pwd
ls | grep txt
echo hello > output.txt
cat < output.txt
cd ..
exit
```

## Testing

The project includes 29 automated integration tests covering
pipelines, redirection, malformed input, failed executions,
signal handling, and child-process cleanup.

```sh
make test
```

## Limitations

The shell supports foreground execution but does not currently
support background jobs, command history, or variable expansion.
