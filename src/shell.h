#ifndef MINISHELL_H
#define MINISHELL_H

#include <stdbool.h>
#include <stddef.h>

typedef enum
{
    REDIR_INPUT,
    REDIR_OUTPUT,
    REDIR_APPEND
} RedirType;

typedef struct
{
    RedirType type;
    char *path;
} Redirection;

typedef struct
{
    char **argv;
    size_t argc;
    Redirection *redirs;
    size_t redir_count;
} Command;

typedef struct
{
    Command *commands;
    size_t count;
} Pipeline;

typedef struct
{
    int last_status;
    bool should_exit;
} ShellState;

int parse_line(const char *line, Pipeline *pipeline);
void free_pipeline(Pipeline *pipeline);

int execute_pipeline(const Pipeline *pipeline, ShellState *state);
void install_shell_signal_handlers(void);
int was_interrupted(void);
void reset_interrupt(void);

#endif
