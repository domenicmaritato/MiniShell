#include "shell.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void process_line(const char *line, ShellState *state)
{
    Pipeline pipeline;
    if (parse_line(line, &pipeline) == -1)
    {
        state->last_status = 2;
        return;
    }
    if (pipeline.count != 0)
        state->last_status = execute_pipeline(&pipeline, state);
    free_pipeline(&pipeline);
}

int main(int argc, char **argv)
{
    ShellState state = {0};
    install_shell_signal_handlers();

    if (argc == 3 && strcmp(argv[1], "-c") == 0)
    {
        process_line(argv[2], &state);
        return state.last_status;
    }
    if (argc != 1)
    {
        fprintf(stderr, "usage: %s [-c command]\n", argv[0]);
        return 2;
    }

    bool interactive = isatty(STDIN_FILENO) && isatty(STDOUT_FILENO);
    char *line = NULL;
    size_t capacity = 0;

    /* Do not read ahead from stdin: child commands may also read from it. */
    setvbuf(stdin, NULL, _IONBF, 0);

    while (!state.should_exit)
    {
        reset_interrupt();
        if (interactive)
        {
            fputs("minishell$ ", stdout);
            fflush(stdout);
        }

        errno = 0;
        ssize_t length = getline(&line, &capacity, stdin);
        if (length == -1)
        {
            if (errno == EINTR || was_interrupted())
            {
                clearerr(stdin);
                state.last_status = 130;
                if (interactive)
                    putchar('\n');
                continue;
            }
            if (ferror(stdin))
            {
                perror("minishell: getline");
                state.last_status = 1;
            }
            else if (interactive)
            {
                putchar('\n');
            }
            break;
        }
        if (was_interrupted())
        {
            state.last_status = 130;
            if (interactive)
                putchar('\n');
            continue;
        }
        if (length > 0 && line[length - 1] == '\n')
            line[length - 1] = '\0';

        process_line(line, &state);
        fflush(stdout);
        if (interactive && was_interrupted())
            putchar('\n');
    }

    free(line);
    return state.last_status;
}
