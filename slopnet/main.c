/*
 * slopnet: network configuration and diagnostics for Slopinux (Stage 9).
 * `slopnet COMMAND ARGS...`; exit 0 on success, 1 on failure, 2 on usage errors.
 */

#include <stdio.h>
#include <string.h>

#include "slopnet.h"

struct command {
    const char *name;
    int (*run)(int argc, char **argv);
    const char *usage;
};

static const struct command commands[] = {
    { "link", cmd_link, "link [show [IFACE]] | link set IFACE up|down" },
    { "addr", cmd_addr, "addr [show [IFACE]] | addr add|del ADDR/LEN dev IFACE" },
    { "route", cmd_route,
      "route [show] | route add|del DEST [via GATEWAY] [dev IFACE] [metric N]" },
    { "up", cmd_up, "up [-n] [-d DIR]" },
    { "ping", cmd_ping, "ping [-c COUNT] [-W SECONDS] HOST" },
    { "connect", cmd_connect, "connect [-W SECONDS] HOST PORT" },
    { "check", cmd_check, "check [-c RESOLV_CONF]" },
    { "dhcp", cmd_dhcp, "dhcp [IFACE]" },
    { "lookup", cmd_lookup, "lookup [-4|-6] [-c RESOLV_CONF] [-H HOSTS] [-p PORT] NAME" },
};

static int usage(void)
{
    (void)fputs("usage: slopnet COMMAND [ARGS...]\ncommands:\n", stderr);
    for (size_t i = 0; i < sizeof commands / sizeof commands[0]; i++)
        (void)fprintf(stderr, "  slopnet %s\n", commands[i].usage);
    return NET_USAGE;
}

int main(int argc, char **argv)
{
    if (argc < 2)
        return usage();
    if (strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0) {
        (void)usage();
        return NET_OK;
    }
    for (size_t i = 0; i < sizeof commands / sizeof commands[0]; i++) {
        if (strcmp(argv[1], commands[i].name) == 0)
            return commands[i].run(argc - 1, argv + 1);
    }
    net_error("%s: unknown command", argv[1]);
    return usage();
}
