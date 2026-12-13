#include <signal.h>
#include <string.h>

#include "signals.h"

static volatile sig_atomic_t g_signal = 0;

static void handle_stop(int signo)
{
    g_signal = signo;
}

int signals_install(void)
{
    const int list[] = { SIGINT, SIGTERM, SIGHUP, SIGQUIT };
    struct sigaction sa;

    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = handle_stop;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;

    for (size_t i = 0; i < sizeof(list) / sizeof(list[0]); i++) {
        if (sigaction(list[i], &sa, NULL) < 0)
            return -1;
    }
    return 0;
}

int signals_ignore_interrupt(void)
{
    struct sigaction sa;

    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = SIG_IGN;
    sigemptyset(&sa.sa_mask);

    return sigaction(SIGINT, &sa, NULL);
}

int signals_received(void)
{
    return g_signal;
}
