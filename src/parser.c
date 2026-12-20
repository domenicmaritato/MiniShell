#include "shell.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef enum {
    TOKEN_END,
    TOKEN_WORD,
    TOKEN_PIPE,
    TOKEN_INPUT,
    TOKEN_OUTPUT,
    TOKEN_APPEND,
    TOKEN_ERROR
} TokenType;

typedef struct {
    TokenType type;
    char *word;
} Token;

static void *checked_realloc(void *ptr, size_t bytes)
{
    void *result = realloc(ptr, bytes);
    if (result == NULL) {
        perror("minishell: allocation");
        exit(EXIT_FAILURE);
    }
    return result;
}

static char *copy_word(const char *word)
{
    size_t length = strlen(word) + 1;
    char *copy = checked_realloc(NULL, length);
    memcpy(copy, word, length);
    return copy;
}

static bool is_operator(char ch)
{
    return ch == '|' || ch == '<' || ch == '>' || ch == '&' || ch == ';';
}

static Token syntax_error(const char *message)
{
    fprintf(stderr, "minishell: syntax error: %s\n", message);
    return (Token){TOKEN_ERROR, NULL};
}

/* Quotes and backslashes are removed here; no expansion is performed. */
static Token next_token(const char **cursor, char *scratch)
{
    const char *p = *cursor;
    while (isspace((unsigned char)*p))
        p++;

    if (*p == '\0') {
        *cursor = p;
        return (Token){TOKEN_END, NULL};
    }

    TokenType type;
    switch (*p) {
    case '|': type = TOKEN_PIPE; break;
    case '<': type = TOKEN_INPUT; break;
    case '>':
        type = TOKEN_OUTPUT;
        if (p[1] == '>') {
            type = TOKEN_APPEND;
            p++;
        }
        break;
    case '&':
    case ';':
        return syntax_error("background jobs and command separators are not supported");
    default: {
        size_t used = 0;
        char quote = '\0';
        while (*p != '\0') {
            char ch = *p;
            if (quote == '\0' && (isspace((unsigned char)ch) || is_operator(ch)))
                break;

            if (ch == '\'' && quote != '"') {
                quote = (quote == '\'') ? '\0' : '\'';
                p++;
            } else if (ch == '"' && quote != '\'') {
                quote = (quote == '"') ? '\0' : '"';
                p++;
            } else if (ch == '\\' && quote != '\'') {
                if (p[1] == '\0')
                    return syntax_error("trailing backslash");
                /* In double quotes preserve backslashes before ordinary letters. */
                if (quote == '"' && p[1] != '"' && p[1] != '\\' && p[1] != '$' && p[1] != '`') {
                    scratch[used++] = *p++;
                } else {
                    p++;
                    scratch[used++] = *p++;
                }
            } else {
                scratch[used++] = *p++;
            }
        }
        if (quote != '\0')
            return syntax_error("unterminated quote");
        scratch[used] = '\0';
        *cursor = p;
        return (Token){TOKEN_WORD, copy_word(scratch)};
    }
    }

    *cursor = p + 1;
    return (Token){type, NULL};
}

static Command *add_command(Pipeline *pipeline)
{
    pipeline->commands = checked_realloc(
        pipeline->commands, (pipeline->count + 1) * sizeof(*pipeline->commands));
    Command *command = &pipeline->commands[pipeline->count++];
    *command = (Command){0};
    return command;
}

static void add_argument(Command *command, char *word)
{
    command->argv = checked_realloc(command->argv,
                                   (command->argc + 2) * sizeof(*command->argv));
    command->argv[command->argc++] = word;
    command->argv[command->argc] = NULL;
}

static void add_redirection(Command *command, RedirType type, char *word)
{
    command->redirs = checked_realloc(
        command->redirs, (command->redir_count + 1) * sizeof(*command->redirs));
    command->redirs[command->redir_count++] = (Redirection){type, word};
}

void free_pipeline(Pipeline *pipeline)
{
    for (size_t i = 0; i < pipeline->count; i++) {
        Command *command = &pipeline->commands[i];
        for (size_t j = 0; j < command->argc; j++)
            free(command->argv[j]);
        for (size_t j = 0; j < command->redir_count; j++)
            free(command->redirs[j].path);
        free(command->argv);
        free(command->redirs);
    }
    free(pipeline->commands);
    *pipeline = (Pipeline){0};
}

int parse_line(const char *line, Pipeline *pipeline)
{
    *pipeline = (Pipeline){0};
    char *scratch = checked_realloc(NULL, strlen(line) + 1);
    const char *cursor = line;
    Token token = next_token(&cursor, scratch);

    if (token.type == TOKEN_END) {
        free(scratch);
        return 0;
    }

    Command *command = add_command(pipeline);
    while (token.type != TOKEN_END) {
        if (token.type == TOKEN_ERROR)
            goto error;
        if (token.type == TOKEN_WORD) {
            add_argument(command, token.word);
        } else if (token.type == TOKEN_PIPE) {
            if (command->argc == 0) {
                syntax_error("expected command before pipe");
                goto error;
            }
            command = add_command(pipeline);
        } else {
            RedirType type = token.type == TOKEN_INPUT ? REDIR_INPUT :
                            token.type == TOKEN_OUTPUT ? REDIR_OUTPUT : REDIR_APPEND;
            Token target = next_token(&cursor, scratch);
            if (target.type != TOKEN_WORD) {
                if (target.type != TOKEN_ERROR)
                    syntax_error("expected a filename after redirection");
                goto error;
            }
            add_redirection(command, type, target.word);
        }
        token = next_token(&cursor, scratch);
    }
    if (command->argc == 0) {
        syntax_error("expected command");
        goto error;
    }

    free(scratch);
    return 0;

error:
    free(scratch);
    free_pipeline(pipeline);
    return -1;
}
