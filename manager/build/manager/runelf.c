/* runelf.c: bin/run of io.github.sarahahzub.webosatl — a compiled launcher. webOS grants the luna-service role
 * only to main, and the apps-repo checker rejects a shell script as main ("Bad app executable"), so
 * main must be an ELF. This one execs the manager script next to it: sh <dir>/run.sh, forwarding
 * SAM's arguments. exec (not fork) keeps the PID, so SAM's signals reach the script unchanged.
 * Built static: no loader dependency at all, so it runs on every webOS release. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <limits.h>

int main(int argc, char **argv)
{
    char exe[PATH_MAX];
    ssize_t n = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
    if (n <= 0) {
        perror("runelf: readlink /proc/self/exe");
        return 127;
    }
    exe[n] = '\0';
    char *slash = strrchr(exe, '/');
    if (!slash || (size_t)(slash - exe) + 8 > sizeof(exe)) {
        fprintf(stderr, "runelf: cannot find run.sh next to %s\n", exe);
        return 127;
    }
    strcpy(slash, "/run.sh");
    char **av = malloc(sizeof(char *) * (argc + 3));
    if (!av)
        return 127;
    av[0] = "sh";
    av[1] = exe;
    for (int i = 1; i < argc; i++)
        av[i + 1] = argv[i];
    av[argc + 1] = NULL;
    execv("/bin/sh", av);
    perror("runelf: exec /bin/sh run.sh");
    return 127;
}
