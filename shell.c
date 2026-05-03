

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <dirent.h>
#include <errno.h>
#include <time.h>
#include <pwd.h>
#include <sys/time.h>
#include <readline/readline.h>
#include <readline/history.h>

#define BUF_SIZE   1024
#define MAX_ARGS   64
#define SHELL_NAME "mysh"

char *get_prompt(char *buf, size_t size);
int   parse_input(char *line, char **args, char **outfile, int *append);
void  run_command(char **args, char *outfile, int append);

void builtin_echo(char **args, FILE *out)
{
    int no_newline = 0, escape = 0, i = 1;

    while (args[i] && args[i][0] == '-' && args[i][1]) {
        int valid = 1;
        for (char *f = args[i]+1; *f; f++) {
            if      (*f == 'n') no_newline = 1;
            else if (*f == 'e') escape     = 1;
            else { valid = 0; break; }
        }
        if (!valid) break;
        i++;
    }

    for (int first = 1; args[i]; i++, first = 0) {
        if (!first) fputc(' ', out);
        if (escape) {
            for (char *s = args[i]; *s; s++) {
                if (*s == '\\' && *(s+1)) {
                    switch (*++s) {
                        case 'n':  fputc('\n', out); break;
                        case 't':  fputc('\t', out); break;
                        case '\\': fputc('\\', out); break;
                        case 'a':  fputc('\a', out); break;
                        default:   fputc('\\', out); fputc(*s, out); break;
                    }
                } else {
                    fputc(*s, out);
                }
            }
        } else {
            fputs(args[i], out);
        }
    }
    if (!no_newline) fputc('\n', out);
}

void builtin_cat(char **args, FILE *out)
{
    int number_lines = 0, show_ends = 0, i = 1;

    while (args[i] && args[i][0] == '-' && args[i][1]) {
        int valid = 1;
        for (char *f = args[i]+1; *f; f++) {
            if      (*f == 'n') number_lines = 1;
            else if (*f == 'A') show_ends    = 1;
            else { valid = 0; break; }
        }
        if (!valid) break;
        i++;
    }

    void print_line(FILE *o, char *buf, int *lnum) {
        if (number_lines) fprintf(o, "%6d\t", (*lnum)++);
        if (show_ends) {
            int len = strlen(buf);
            if (len > 0 && buf[len-1] == '\n') buf[len-1] = '\0';
            fprintf(o, "%s$\n", buf);
        } else {
            fputs(buf, o);
        }
    }

    if (!args[i]) {
        char buf[BUF_SIZE]; int ln = 1;
        while (fgets(buf, sizeof(buf), stdin))
            print_line(out, buf, &ln);
        return;
    }

    for (; args[i]; i++) {
        FILE *f = fopen(args[i], "r");
        if (!f) { fprintf(stderr, SHELL_NAME ": cat: %s: %s\n", args[i], strerror(errno)); continue; }
        char buf[BUF_SIZE]; int ln = 1;
        while (fgets(buf, sizeof(buf), f))
            print_line(out, buf, &ln);
        fclose(f);
    }
}

void builtin_touch(char **args)
{
    int no_create = 0, i = 1;

    while (args[i] && args[i][0] == '-' && args[i][1]) {
        int valid = 1;
        for (char *f = args[i]+1; *f; f++) {
            if      (*f == 'c') no_create = 1;
            else if (*f == 'a') {}
            else { valid = 0; break; }
        }
        if (!valid) break;
        i++;
    }

    if (!args[i]) { fprintf(stderr, SHELL_NAME ": touch: missing file operand\n"); return; }

    for (; args[i]; i++) {
        if (utimes(args[i], NULL) == 0) continue;  
        if (no_create) continue;
        int fd = open(args[i], O_CREAT | O_WRONLY, 0644);
        if (fd < 0) fprintf(stderr, SHELL_NAME ": touch: cannot touch '%s': %s\n", args[i], strerror(errno));
        else        close(fd);
    }
}

void builtin_pwd(char **args)
{
    int physical = 0;
    for (int i = 1; args[i]; i++)
        if (args[i][0] == '-')
            for (char *f = args[i]+1; *f; f++)
                if (*f == 'P') physical = 1;

    char buf[4096];
    if (physical) {
        if (!realpath(".", buf)) { fprintf(stderr, SHELL_NAME ": pwd: %s\n", strerror(errno)); return; }
    } else {
        if (!getcwd(buf, sizeof(buf))) { fprintf(stderr, SHELL_NAME ": pwd: %s\n", strerror(errno)); return; }
    }
    printf("%s\n", buf);
}


void builtin_cd(char **args)
{
    const char *path;
    if (!args[1] || strcmp(args[1], "~") == 0) {
        path = getenv("HOME");
        if (!path) { struct passwd *pw = getpwuid(getuid()); path = pw ? pw->pw_dir : "/"; }
    } else {
        path = args[1];
    }
    if (chdir(path) != 0)
        fprintf(stderr, SHELL_NAME ": cd: %s: %s\n", path, strerror(errno));
}


void exec_external(char **args)
{
    pid_t pid = fork();
    if (pid < 0) { perror(SHELL_NAME ": fork"); return; }
    if (pid == 0) {
        execvp(args[0], args);
        fprintf(stderr, SHELL_NAME ": command not found: %s\n", args[0]);
        exit(127);
    }
    waitpid(pid, NULL, 0);
}


void run_piped_builtin(char **largs, char **rargs)
{
    int pfd[2];
    if (pipe(pfd) < 0) { perror(SHELL_NAME ": pipe"); return; }

    pid_t p1 = fork();
    if (p1 == 0) {
        close(pfd[0]);
        FILE *wf = fdopen(pfd[1], "w");
        if (!wf) exit(1);
        if      (strcmp(largs[0], "echo") == 0) builtin_echo(largs, wf);
        else if (strcmp(largs[0], "cat")  == 0) builtin_cat (largs, wf);
        fclose(wf);
        exit(0);
    }

    pid_t p2 = fork();
    if (p2 == 0) {
        close(pfd[1]);
        dup2(pfd[0], STDIN_FILENO);
        close(pfd[0]);
        execvp(rargs[0], rargs);
        fprintf(stderr, SHELL_NAME ": command not found: %s\n", rargs[0]);
        exit(127);
    }

    close(pfd[0]); close(pfd[1]);
    waitpid(p1, NULL, 0);
    waitpid(p2, NULL, 0);
}

void run_piped_external(char **largs, char **rargs)
{
    int pfd[2];
    if (pipe(pfd) < 0) { perror(SHELL_NAME ": pipe"); return; }

    pid_t p1 = fork();
    if (p1 == 0) {
        close(pfd[0]); dup2(pfd[1], STDOUT_FILENO); close(pfd[1]);
        execvp(largs[0], largs);
        fprintf(stderr, SHELL_NAME ": command not found: %s\n", largs[0]);
        exit(127);
    }

    pid_t p2 = fork();
    if (p2 == 0) {
        close(pfd[1]); dup2(pfd[0], STDIN_FILENO); close(pfd[0]);
        execvp(rargs[0], rargs);
        fprintf(stderr, SHELL_NAME ": command not found: %s\n", rargs[0]);
        exit(127);
    }

    close(pfd[0]); close(pfd[1]);
    waitpid(p1, NULL, 0);
    waitpid(p2, NULL, 0);
}


char *get_prompt(char *buf, size_t size)
{
    char hostname[256] = "unknown";
    gethostname(hostname, sizeof(hostname));

    char *username = getenv("USER");
    if (!username) {
        struct passwd *pw = getpwuid(getuid());
        username = pw ? pw->pw_name : "user";
    }

    char cwd[1024];
    if (!getcwd(cwd, sizeof(cwd))) strcpy(cwd, "?");

    char *home = getenv("HOME");
    char display[1024];
    if (home && strncmp(cwd, home, strlen(home)) == 0)
        snprintf(display, sizeof(display), "~%s", cwd + strlen(home));
    else
        strncpy(display, cwd, sizeof(display));

    snprintf(buf, size, "%s@%s:%s$ ", hostname, username, display);
    return buf;
}

int parse_input(char *line, char **args, char **outfile, int *append)
{
    *outfile = NULL;
    *append  = 0;
    int count = 0;

    line[strcspn(line, "\n")] = '\0';

    char *p = line;
    while (*p) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;

        if (*p == '>') {
            p++;
            if (*p == '>') { *append = 1; p++; }
            while (*p == ' ' || *p == '\t') p++;
            *outfile = p;
            while (*p && *p != ' ' && *p != '\t') p++;
            if (*p) *p++ = '\0';
            continue;
        }

        if (*p == '"' || *p == '\'') {
            char q = *p++;
            args[count++] = p;
            while (*p && *p != q) p++;
            if (*p) *p++ = '\0';
            continue;
        }

        args[count++] = p;
        while (*p && *p != ' ' && *p != '\t' && *p != '>') p++;
        if (*p == '>') {
            *p = '\0';

            char *gt = p;
            *gt = '>'; 
            *p = '\0';  
            p++; 
            if (*p == '>') { *append = 1; p++; }
            while (*p == ' ' || *p == '\t') p++;
            *outfile = p;
            while (*p && *p != ' ' && *p != '\t') p++;
            if (*p) *p++ = '\0';
        } else if (*p) {
            *p++ = '\0';
        }
    }
    args[count] = NULL;
    return count;
}


void run_command(char **args, char *outfile, int append)
{
    if (!args[0]) return;

    int saved_stdout = -1;
    if (outfile) {
        saved_stdout = dup(STDOUT_FILENO);
        int flags = O_WRONLY | O_CREAT | (append ? O_APPEND : O_TRUNC);
        int fd = open(outfile, flags, 0644);
        if (fd < 0) {
            fprintf(stderr, SHELL_NAME ": cannot open '%s': %s\n", outfile, strerror(errno));
            return;
        }
        dup2(fd, STDOUT_FILENO);
        close(fd);
    }

    if (strcmp(args[0], "exit") == 0 || strcmp(args[0], "quit") == 0) {
        printf("Goodbye!\n"); exit(0);
    }
    if (strcmp(args[0], "cd")    == 0) { builtin_cd(args);    goto restore; }
    if (strcmp(args[0], "echo")  == 0) { builtin_echo(args, stdout); goto restore; }
    if (strcmp(args[0], "cat")   == 0) { builtin_cat(args, stdout);  goto restore; }
    if (strcmp(args[0], "touch") == 0) { builtin_touch(args); goto restore; }
    if (strcmp(args[0], "pwd")   == 0) { builtin_pwd(args);   goto restore; }

    exec_external(args);

restore:
    if (saved_stdout >= 0) {
        fflush(stdout);
        dup2(saved_stdout, STDOUT_FILENO);
        close(saved_stdout);
    }
}


int split_pipe(char *line, char **left, char **right)
{
    int in_quote = 0; char qc = 0;
    for (char *p = line; *p; p++) {
        if (!in_quote && (*p == '\'' || *p == '"')) { in_quote = 1; qc = *p; }
        else if (in_quote && *p == qc)              { in_quote = 0; }
        else if (!in_quote && *p == '|') {
            *p = '\0';
            *left  = line;
            *right = p + 1;
            return 1;
        }
    }
    return 0;
}


int main(void)
{
    char  prompt[512];
    char *args[MAX_ARGS];
    char  buf_l[BUF_SIZE], buf_r[BUF_SIZE];

    using_history();
    printf("Welcome to " SHELL_NAME "! Type 'exit' to quit.\n");

    while (1) {
        char *line = readline(get_prompt(prompt, sizeof(prompt)));

        if (!line) { printf("\nGoodbye!\n"); break; }  

        char *t = line;
        while (*t == ' ' || *t == '\t') t++;
        if (!*t) { free(line); continue; }

        add_history(line);

        char mline[BUF_SIZE];
        strncpy(mline, line, sizeof(mline)-1);
        mline[sizeof(mline)-1] = '\0';
        free(line);

        char *lp = NULL, *rp = NULL;
        char tmp[BUF_SIZE];
        strncpy(tmp, mline, sizeof(tmp)-1);

        if (split_pipe(tmp, &lp, &rp)) {
            char *largs[MAX_ARGS], *rargs[MAX_ARGS];
            char *d1 = NULL, *d2 = NULL; int a1 = 0, a2 = 0;
            strncpy(buf_l, lp, sizeof(buf_l)-1);
            strncpy(buf_r, rp, sizeof(buf_r)-1);
            parse_input(buf_l, largs, &d1, &a1);
            parse_input(buf_r, rargs, &d2, &a2);

            if (largs[0] && rargs[0]) {
                if (strcmp(largs[0], "echo") == 0 || strcmp(largs[0], "cat") == 0)
                    run_piped_builtin(largs, rargs);
                else
                    run_piped_external(largs, rargs);
            }
            continue;
        }

        char *outfile = NULL; int append = 0;
        parse_input(mline, args, &outfile, &append);
        if (args[0]) run_command(args, outfile, append);
    }

    return 0;
}
