#include "shell.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static volatile sig_atomic_t interrupted = 0;

static void handle_interrupt(int signo)
{
    (void)signo;
    interrupted = 1;
}

void install_shell_signal_handlers(void)
{
    struct sigaction action = {0};
    sigemptyset(&action.sa_mask);
    action.sa_handler = handle_interrupt;
    if (sigaction(SIGINT, &action, NULL) == -1)
    {
        perror("minishell: sigaction");
        exit(EXIT_FAILURE);
    }
    action.sa_handler = SIG_IGN;
    if (sigaction(SIGQUIT, &action, NULL) == -1)
    {
        perror("minishell: sigaction");
        exit(EXIT_FAILURE);
    }
}

int was_interrupted(void) { return interrupted != 0; }
void reset_interrupt(void) { interrupted = 0; }

static void restore_child_signals(void)
{
    struct sigaction action = {0};
    sigemptyset(&action.sa_mask);
    action.sa_handler = SIG_DFL;
    if (sigaction(SIGINT, &action, NULL) == -1 ||
        sigaction(SIGQUIT, &action, NULL) == -1)
    {
        perror("minishell: sigaction");
        _exit(1);
    }
}

typedef enum
{
    NOT_BUILTIN,
    BUILTIN_CD,
    BUILTIN_PWD,
    BUILTIN_EXIT,
    BUILTIN_HELP
} Builtin;

static Builtin builtin_type(const Command *command)
{
    const char *name = command->argv[0];
    if (strcmp(name, "cd") == 0)
        return BUILTIN_CD;
    if (strcmp(name, "pwd") == 0)
        return BUILTIN_PWD;
    if (strcmp(name, "exit") == 0)
        return BUILTIN_EXIT;
    if (strcmp(name, "help") == 0)
        return BUILTIN_HELP;
    return NOT_BUILTIN;
}

static int builtin_pwd(const Command *command)
{
    if (command->argc != 1)
    {
        fprintf(stderr, "minishell: usage: pwd\n");
        return 2;
    }
    size_t size = 256;
    char *path = NULL;
    while (1)
    {
        char *new_path = realloc(path, size);
        if (new_path == NULL)
        {
            perror("minishell: pwd");
            free(path);
            return 1;
        }
        path = new_path;
        if (getcwd(path, size) != NULL)
        {
            puts(path);
            free(path);
            return 0;
        }
        if (errno != ERANGE)
        {
            perror("minishell: pwd");
            free(path);
            return 1;
        }
        size *= 2;
    }
}

static int run_builtin(Builtin kind, const Command *command, ShellState *state)
{
    switch (kind)
    {
    case BUILTIN_CD:
    {
        if (command->argc > 2)
        {
            fprintf(stderr, "minishell: usage: cd [directory]\n");
            return 2;
        }
        const char *path = command->argc == 2 ? command->argv[1] : getenv("HOME");
        if (path == NULL)
        {
            fprintf(stderr, "minishell: cd: HOME is not set\n");
            return 1;
        }
        if (chdir(path) == -1)
        {
            fprintf(stderr, "minishell: cd: %s: %s\n", path, strerror(errno));
            return 1;
        }
        return 0;
    }
    case BUILTIN_PWD:
        return builtin_pwd(command);
    case BUILTIN_EXIT:
    {
        if (command->argc > 2)
        {
            fprintf(stderr, "minishell: usage: exit [0-255]\n");
            return 2;
        }
        int status = state->last_status;
        if (command->argc == 2)
        {
            char *end;
            errno = 0;
            long value = strtol(command->argv[1], &end, 10);
            if (errno != 0 || end == command->argv[1] || *end != '\0' ||
                value < 0 || value > 255)
            {
                fprintf(stderr, "minishell: exit: expected a status from 0 to 255\n");
                return 2;
            }
            status = (int)value;
        }
        state->should_exit = true;
        return status;
    }
    case BUILTIN_HELP:
        puts("Built-ins: cd [directory], pwd, exit [0-255], help");
        puts("Operators: | (pipeline), < (input), > (overwrite), >> (append)");
        puts("Single/double quotes and backslash escapes are supported.");
        puts("No background jobs, expansion, command substitution, or job control.");
        return 0;
    default:
        return 1;
    }
}

static int connect_fd(int from, int to)
{
    if (from == to)
        return 0;
    if (dup2(from, to) == -1)
    {
        perror("minishell: dup2");
        return -1;
    }
    return 0;
}

/* Apply explicit redirections after pipe endpoints, in left-to-right order. */
static int apply_redirections(const Command *command)
{
    for (size_t i = 0; i < command->redir_count; i++)
    {
        Redirection redir = command->redirs[i];
        int flags, target;
        if (redir.type == REDIR_INPUT)
        {
            flags = O_RDONLY;
            target = STDIN_FILENO;
        }
        else
        {
            flags = O_WRONLY | O_CREAT |
                    (redir.type == REDIR_APPEND ? O_APPEND : O_TRUNC);
            target = STDOUT_FILENO;
        }

        int fd = open(redir.path, flags, 0666);
        if (fd == -1)
        {
            fprintf(stderr, "minishell: %s: %s\n", redir.path, strerror(errno));
            return -1;
        }
        int result = connect_fd(fd, target);
        if (fd != target)
            close(fd);
        if (result == -1)
            return -1;
    }
    return 0;
}

/* A standalone builtin runs in the shell process so cd and exit persist. */
static int run_parent_builtin(Builtin kind, const Command *command, ShellState *state)
{
    if (command->redir_count == 0)
        return run_builtin(kind, command, state);

    fflush(NULL);
    int input = dup(STDIN_FILENO);
    int output = dup(STDOUT_FILENO);
    if (input == -1 || output == -1)
    {
        perror("minishell: dup");
        if (input != -1)
            close(input);
        if (output != -1)
            close(output);
        return 1;
    }

    int status = 1;
    if (apply_redirections(command) == 0)
        status = run_builtin(kind, command, state);

    fflush(NULL);
    int restore_input = connect_fd(input, STDIN_FILENO);
    int restore_output = connect_fd(output, STDOUT_FILENO);
    close(input);
    close(output);
    if (restore_input == -1 || restore_output == -1)
    {
        state->should_exit = true;
        return 1;
    }
    return status;
}

static void run_child(const Command *command, int previous_read, int next_pipe[2],
                      ShellState state)
{
    restore_child_signals();

    if (previous_read != -1 && connect_fd(previous_read, STDIN_FILENO) == -1)
        _exit(1);
    if (next_pipe[1] != -1 && connect_fd(next_pipe[1], STDOUT_FILENO) == -1)
        _exit(1);

    /* Every child closes unused endpoints so readers eventually see EOF. */
    if (previous_read != -1)
        close(previous_read);
    if (next_pipe[0] != -1)
        close(next_pipe[0]);
    if (next_pipe[1] != -1)
        close(next_pipe[1]);

    if (apply_redirections(command) == -1)
        _exit(1);

    Builtin kind = builtin_type(command);
    if (kind != NOT_BUILTIN)
    {
        int status = run_builtin(kind, command, &state);
        fflush(NULL);
        _exit(status);
    }

    execvp(command->argv[0], command->argv);
    int saved_errno = errno;
    fprintf(stderr, "minishell: %s: %s\n", command->argv[0], strerror(saved_errno));
    _exit(saved_errno == ENOENT ? 127 : 126);
}

static int wait_for_child(pid_t pid)
{
    int status;
    pid_t result;
    do
    {
        result = waitpid(pid, &status, 0);
    } while (result == -1 && errno == EINTR);

    if (result == -1)
    {
        perror("minishell: waitpid");
        return 1;
    }
    if (WIFEXITED(status))
        return WEXITSTATUS(status);
    if (WIFSIGNALED(status))
        return 128 + WTERMSIG(status);
    return 1;
}

int execute_pipeline(const Pipeline *pipeline, ShellState *state)
{
    if (pipeline->count == 0)
        return state->last_status;

    if (pipeline->count == 1)
    {
        Builtin kind = builtin_type(&pipeline->commands[0]);
        if (kind != NOT_BUILTIN)
            return run_parent_builtin(kind, &pipeline->commands[0], state);
    }

    pid_t *children = calloc(pipeline->count, sizeof(*children));
    if (children == NULL)
    {
        perror("minishell: allocation");
        return 1;
    }

    /* Keep only the previous read end and the next pipe open in the parent. */
    int previous_read = -1;
    size_t started = 0;
    int status = 0;
    fflush(NULL); /* Avoid duplicating buffered shell output after fork. */

    for (size_t i = 0; i < pipeline->count; i++)
    {
        int next_pipe[2] = {-1, -1};
        if (i + 1 < pipeline->count && pipe(next_pipe) == -1)
        {
            perror("minishell: pipe");
            status = 1;
            break;
        }

        pid_t pid = fork();
        if (pid == 0)
            run_child(&pipeline->commands[i], previous_read, next_pipe, *state);

        if (pid == -1)
        {
            perror("minishell: fork");
            if (next_pipe[0] != -1)
                close(next_pipe[0]);
            if (next_pipe[1] != -1)
                close(next_pipe[1]);
            status = 1;
            break;
        }

        children[started++] = pid;
        if (previous_read != -1)
            close(previous_read);
        if (next_pipe[1] != -1)
            close(next_pipe[1]);
        previous_read = next_pipe[0];
    }

    if (previous_read != -1)
        close(previous_read);

    if (started != pipeline->count)
    {
        /* A partial pipeline cannot complete reliably; terminate and reap it. */
        for (size_t i = 0; i < started; i++)
            kill(children[i], SIGKILL);
    }

    /* Wait for every direct child, even if only the last stage supplies status. */
    for (size_t i = 0; i < started; i++)
    {
        int child_status = wait_for_child(children[i]);
        if (i + 1 == pipeline->count)
            status = child_status;
    }

    free(children);
    return status;
}
