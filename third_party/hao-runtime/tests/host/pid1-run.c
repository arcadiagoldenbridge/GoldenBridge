/*
 * pid1-run — run a guest through hao with the PID 1 code-only guard on, and
 * say how it ended (exit status, or signal) instead of losing that in a
 * shell's exit code. The local stand-in for tests/host/pid1-exec-sim.sh on
 * systems without timeout(1).
 *
 *   pid1-run TIMEOUT_SECONDS HAO GUEST_ROOT GUEST [HAO-ARGS...]
 *
 * HAO_PID1_SIM makes hao_pid1_native_blocked() true in a HAO_TEST_SWITCHES
 * build: every shared-cache library comes from the guest arm64e cache and no
 * host cache code is bound, as in PID 1. This program only starts it, waits,
 * and reports; it runs no guest code itself.
 */
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    if (argc < 5) {
        fprintf(stderr, "usage: %s TIMEOUT HAO GUEST_ROOT GUEST [HAO-ARGS...]\n", argv[0]);
        return 2;
    }
    long timeout = strtol(argv[1], NULL, 10);
    if (timeout <= 0) timeout = 900;

    setenv("HAO_PID1_SIM", "1", 1);
    /* every guest fault and trap prints its guest pc, image and frames */
    setenv("HAO_SIM_FAULT_REPORT", "1", 1);
    setenv("HAO_GUEST_ROOT", argv[3], 1);
    setenv("HOME", "/tmp", 1);
    setenv("PATH", "/usr/bin:/bin", 1);

    /* argv[2] is hao, argv[4] the guest; the rest are hao's own switches */
    char **av = calloc((size_t)argc + 2, sizeof *av);
    if (!av) return 2;
    int n = 0;
    av[n++] = argv[2];
    for (int i = 5; i < argc; i++) av[n++] = argv[i];
    av[n++] = argv[4];
    av[n] = NULL;

    pid_t pid = fork();
    if (pid < 0) { perror("pid1-run: fork"); return 2; }
    if (pid == 0) {
        execv(argv[2], av);
        perror("pid1-run: execv");
        _exit(127);
    }
    int status = 0, timed_out = 0;
    for (long waited = 0;; waited++) {
        pid_t r = waitpid(pid, &status, WNOHANG);
        if (r == pid) break;
        if (r < 0 && errno != EINTR) { perror("pid1-run: waitpid"); return 2; }
        if (waited >= timeout * 10) { timed_out = 1; kill(pid, SIGTERM); usleep(2000000); kill(pid, SIGKILL); waitpid(pid, &status, 0); break; }
        usleep(100000);
    }
    if (timed_out) { printf("pid1-run: TIMEOUT after %ld s\n", timeout); return 124; }
    if (WIFSIGNALED(status)) {
        printf("pid1-run: signal %d (%s)%s\n", WTERMSIG(status), strsignal(WTERMSIG(status)),
               WCOREDUMP(status) ? ", core dumped" : "");
        return 128 + WTERMSIG(status);
    }
    printf("pid1-run: exit %d\n", WEXITSTATUS(status));
    return WEXITSTATUS(status);
}
