// A small shell.
//
//   ls /bin | wc > /tmp/count      pipes and redirection (>, >>, <)
//   sleep 5 &                      run in the background
//   echo "one  word" 'another'     quotes, and \ before a character
//   cd /tmp ; ls                   one after the other
//   echo $?                        the result of the last command
//
// "sh file" runs the commands in a file, and "sh -c command" runs one.

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

#define LINE_SIZE     256
#define MAX_WORDS     64
#define MAX_COMMANDS  8

// Operators become words that no real word can be equal to, because the addresses are
// compared rather than the text.
static char PIPE[] = "|", INPUT[] = "<", OUTPUT[] = ">", APPEND[] = ">>",
            BACKGROUND[] = "&", NEXT[] = ";";

static int interactive;
static struct termios settings; // of the terminal, when the shell started
static int last_result;

// Reading and splitting lines

// Reads up to and including the next \n, one character at a time so that nothing after
// it is lost. Returns 0 at the end of the file.
static int read_line(int fd, char *line)
{
    int length = 0;
    char c;
    while (read(fd, &c, 1) == 1) {
        if (c == '\n') {
            line[length] = '\0';
            return 1;
        }
        if (length < LINE_SIZE - 1)
            line[length++] = c;
    }
    line[length] = '\0';
    return length > 0;
}

static char *find_operator(const char **text)
{
    char c = **text;
    if (c == '>' && (*text)[1] == '>') {
        *text += 2;
        return APPEND;
    }
    char *found = c == '|' ? PIPE : c == '<' ? INPUT : c == '>' ? OUTPUT
                : c == '&' ? BACKGROUND : c == ';' ? NEXT : NULL;
    if (found)
        (*text)++;
    return found;
}

// Splits the first part of a line, up to and including a ; or &, into words. The words
// are copied to storage, which has to be large enough for the line, with some extra
// for $?. Moves *line past that part. Returns how many words there are, or -1 if they
// make no sense.
//
// It's one part at a time because $? in the second part is the result of the first.
static int split(const char **line, char *storage, char **words)
{
    const char *text = *line;
    int count = 0;
    for (;;) {
        while (*text == ' ' || *text == '\t')
            text++;
        if (*text == '\0' || *text == '#') { // the rest is a comment
            *line = "";
            return count;
        }
        if (count == MAX_WORDS) {
            printf("sh: too many words\n");
            return -1;
        }

        char *operator = find_operator(&text);
        if (operator) {
            words[count++] = operator;
            if (operator == NEXT || operator == BACKGROUND) {
                *line = text;
                return count;
            }
            continue;
        }

        words[count++] = storage;
        char quote = '\0'; // the kind of quotes we are in, if any
        while (*text && (quote || !strchr(" \t|<>&;", *text))) {
            if (*text == quote) {
                quote = '\0';
                text++;
            } else if (!quote && (*text == '"' || *text == '\'')) {
                quote = *text++;
            } else if (*text == '\\' && quote != '\'' && text[1]) {
                *storage++ = text[1];
                text += 2;
            } else if (*text == '$' && text[1] == '?' && quote != '\'') {
                storage += sprintf(storage, "%d", last_result);
                text += 2;
            } else {
                *storage++ = *text++;
            }
        }
        if (quote) {
            printf("sh: missing %c\n", quote);
            return -1;
        }
        *storage++ = '\0';
    }
}

// Running commands

struct command {
    char *argv[MAX_WORDS + 1];
    int argc;
    char *input, *output; // files to use instead, or NULL
    int append;
};

// Built-in commands change the shell itself, so they can't be separate programs.
// Returns 0 if this isn't one.
static int run_builtin(const struct command *command)
{
    const char *name = command->argv[0];
    const char *argument = command->argc > 1 ? command->argv[1] : NULL;

    if (strcmp(name, "cd") == 0) {
        last_result = chdir(argument ? argument : "/") != 0;
        if (last_result)
            printf("cd: %s: %s\n", argument, strerror(errno));
    } else if (strcmp(name, "exit") == 0) {
        exit(argument ? atoi(argument) : last_result);
    } else if (strcmp(name, "help") == 0) {
        printf("Built in: cd, exit, help. Everything in /bin and /sd/bin is a command"
               " too:\n");
        char *argv[] = { "ls", "/bin", NULL };
        fflush(stdout);
        if (fork() == 0) {
            execvp("ls", argv);
            _exit(127);
        }
        wait(NULL);
        last_result = 0;
    } else {
        return 0;
    }
    return 1;
}

// Makes fd refer to this file instead. Only used in a child process.
static void redirect(int fd, const char *path, int flags)
{
    int file = open(path, flags, 0644);
    if (file < 0) {
        dprintf(2, "sh: %s: %s\n", path, strerror(errno));
        _exit(1);
    }
    dup2(file, fd);
    close(file);
}

static void run_in_child(struct command *command)
{
    if (command->input)
        redirect(0, command->input, O_RDONLY);
    if (command->output)
        redirect(1, command->output,
                 O_WRONLY | O_CREAT | (command->append ? O_APPEND : O_TRUNC));

    if (run_builtin(command)) {
        fflush(stdout);
        _exit(last_result);
    }
    execvp(command->argv[0], command->argv);
    if (errno == ENOENT)
        dprintf(2, "%s: not found\n", command->argv[0]);
    else
        dprintf(2, "%s: %s\n", command->argv[0], strerror(errno));
    _exit(127);
}

// Editors and the like change how the terminal works, and put it back when they end. If one of
// them was stopped, nobody has done that.
static void restore_terminal(void)
{
    struct termios now;
    if (tcgetattr(0, &now) < 0 || now.c_lflag == settings.c_lflag)
        return;
    tcsetattr(0, TCSAFLUSH, &settings);
    // Leave the other screen, show the cursor, and use normal colors.
    printf("\033[?1049l\033[?25h\033[m");
}

// Runs commands at the same time, each one's output connected to the next one's input.
static void run_pipeline(struct command *commands, int count, int background)
{
    if (count == 1 && !background && !commands[0].input && !commands[0].output
        && run_builtin(&commands[0]))
        return;

    pid_t pids[MAX_COMMANDS];
    int started = 0;
    int group = 0; // the pid of the first one
    int input = 0; // where the next command reads from
    for (int i = 0; i < count; i++) {
        int fds[2] = { -1, 1 };
        if (i + 1 < count && pipe(fds) < 0) {
            perror("sh: pipe");
            break;
        }

        // printf() collects its output and writes it later. If any of that is left when
        // the process is copied, both copies will write it.
        fflush(stdout);
        pid_t pid = fork();
        if (pid == 0) {
            if (interactive) {
                setpgid(0, group);
                if (!background)
                    tcsetpgrp(0, group ? group : getpid());
                signal(SIGINT, SIG_DFL);
            }
            if (input != 0) {
                dup2(input, 0);
                close(input);
            }
            if (fds[1] != 1) {
                dup2(fds[1], 1);
                close(fds[1]);
                close(fds[0]);
            }
            run_in_child(&commands[i]);
        }

        // The shell has to close its copies. A reader only sees the end of a pipe once
        // everyone who could write to it has closed it.
        if (input != 0)
            close(input);
        if (fds[1] != 1)
            close(fds[1]);
        input = fds[0] < 0 ? 0 : fds[0];

        if (pid < 0) {
            perror("sh: fork");
            break;
        }
        if (!group)
            group = pid;
        if (interactive)
            setpgid(pid, group); // both do this, since either may be first
        pids[started++] = pid;
    }
    if (input != 0)
        close(input);

    if (background) {
        if (started > 0)
            printf("[%d]\n", pids[started - 1]);
        return;
    }

    // Wait for all of them, but not for others that are still running in the background. The
    // result is that of the last one.
    for (int i = 0; i < started; i++) {
        int status;
        if (waitpid(pids[i], &status, 0) < 0)
            continue;
        if (WIFSIGNALED(status) && interactive)
            restore_terminal();
        if (i + 1 < started)
            continue;
        last_result = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
        if (WIFSIGNALED(status) && WTERMSIG(status) == SIGINT)
            printf("^C\n");
    }
    if (interactive)
        tcsetpgrp(0, getpid());
}

static int is_operator(const char *word)
{
    return word == PIPE || word == INPUT || word == OUTPUT || word == APPEND
        || word == BACKGROUND || word == NEXT;
}

// Runs a pipeline that has been split into words. Returns 0 if there is something wrong
// with it.
static int run_words(char **words, int word_count)
{
    static struct command commands[MAX_COMMANDS];
    memset(commands, 0, sizeof commands);

    int background = words[word_count - 1] == BACKGROUND;
    if (background || words[word_count - 1] == NEXT)
        word_count--;

    struct command *command = commands;
    for (int i = 0; i < word_count; i++) {
        char *word = words[i];
        if (word == INPUT || word == OUTPUT || word == APPEND) {
            if (i + 1 == word_count || is_operator(words[i + 1])) {
                printf("sh: a file name is missing after %s\n", word);
                return 0;
            }
            if (word == INPUT)
                command->input = words[++i];
            else
                command->output = words[++i];
            command->append = word == APPEND;
        } else if (word != PIPE) {
            command->argv[command->argc++] = word;
        } else if (command->argc == 0) {
            break; // reported below
        } else if (++command == commands + MAX_COMMANDS) {
            printf("sh: too many commands in one pipeline\n");
            return 0;
        }
    }

    if (command->argc == 0) {
        printf("sh: a command is missing\n");
        return 0;
    }
    run_pipeline(commands, command - commands + 1, background);
    return 1;
}

static void run_line(const char *line)
{
    while (*line) {
        static char storage[LINE_SIZE * 2];
        char *words[MAX_WORDS];
        int word_count = split(&line, storage, words);
        if (word_count == 0)
            return;
        if (word_count < 0 || !run_words(words, word_count)) {
            last_result = 2;
            return;
        }
    }
}

static void print_prompt(void)
{
    // Report background processes that have finished since the last time.
    int status;
    pid_t pid;
    while ((pid = waitpid(-1, &status, WNOHANG)) > 0)
        printf("[%d] finished\n", pid);

    char directory[256];
    printf("%s$ ", getcwd(directory, sizeof directory) ? directory : "?");
    fflush(stdout); // it doesn't end in \n, so it wouldn't show up yet
}

int main(int argc, char **argv)
{
    char line[LINE_SIZE];

    if (argc > 2 && strcmp(argv[1], "-c") == 0) {
        run_line(argv[2]);
        return last_result;
    }

    int input = 0;
    if (argc > 1) {
        input = open(argv[1], O_RDONLY);
        if (input < 0) {
            printf("sh: %s: %s\n", argv[1], strerror(errno));
            return 127;
        }
    } else {
        interactive = isatty(0);
    }

    if (interactive) {
        signal(SIGINT, SIG_IGN); // Ctrl-C is for the command, not for us
        setpgid(0, 0);
        tcsetpgrp(0, getpid());
        tcgetattr(0, &settings);
    }
    for (;;) {
        if (interactive)
            print_prompt();
        if (!read_line(input, line))
            break;
        run_line(line);
    }
    if (interactive)
        printf("exit\n");
    return last_result;
}
