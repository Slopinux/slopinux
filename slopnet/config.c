/*
 * slopnet up: apply the boot network configuration (Stage 9 #6).
 *
 * One file per interface, /etc/slop/slopnet/IFACE.conf, in `key = value` lines:
 *   method = static | dhcp      (default static; dhcp leaves addresses to slopnet dhcp)
 *   address = ADDR/LEN          (static, repeatable, IPv4 or IPv6)
 *   gateway = ADDR              (static, at most one per address family)
 *   nameserver = ADDR           (repeatable; at most 3 in all files)
 * `lo` is always brought up. Every file is read and checked before anything changes.
 * Nameservers, if any, replace /etc/resolv.conf. `-n` prints the plan instead.
 */

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <net/if.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "netlink.h"
#include "slopnet.h"

#define UP_USAGE "up [-n] [-d DIR]"
#define CONFIG_DIR "/etc/slop/slopnet"
#define RESOLV_CONF "/etc/resolv.conf"
#define MAX_IFACES 8
#define MAX_ADDRS 8
#define MAX_NAMESERVERS 3
#define MAX_LINE 256
#define MAX_FILE 8192

struct iface_conf {
    char name[IF_NAMESIZE];
    int dhcp;
    int naddrs;
    struct slop_addr addr[MAX_ADDRS];
    int prefix[MAX_ADDRS];
    int have_gw4;
    int have_gw6;
    struct slop_addr gw4;
    struct slop_addr gw6;
};

struct net_conf {
    int nifaces;
    struct iface_conf iface[MAX_IFACES];
    int nns;
    struct slop_addr ns[MAX_NAMESERVERS];
};

static char *trim(char *s)
{
    char *end;

    while (*s == ' ' || *s == '\t')
        s++;
    end = s + strlen(s);
    while (end > s && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r'))
        *--end = '\0';
    return s;
}

static int parse_line(struct net_conf *conf, struct iface_conf *ifc, const char *path,
                      int lineno, char *line)
{
    char *eq;
    char *key;
    char *value;
    struct slop_addr addr;
    int prefix;

    line = trim(line);
    if (*line == '\0' || *line == '#')
        return 0;
    eq = strchr(line, '=');
    if (eq == NULL) {
        net_error("%s:%d: expected key = value", path, lineno);
        return -1;
    }
    *eq = '\0';
    key = trim(line);
    value = trim(eq + 1);
    if (strcmp(key, "method") == 0) {
        if (strcmp(value, "static") == 0) {
            ifc->dhcp = 0;
        } else if (strcmp(value, "dhcp") == 0) {
            ifc->dhcp = 1;
        } else {
            net_error("%s:%d: method must be static or dhcp", path, lineno);
            return -1;
        }
    } else if (strcmp(key, "address") == 0) {
        if (net_parse_prefix(value, &addr, &prefix) < 0 || prefix < 0 ||
            strcmp(value, "default") == 0) {
            net_error("%s:%d: %s: expected ADDRESS/LENGTH", path, lineno, value);
            return -1;
        }
        if (ifc->naddrs == MAX_ADDRS) {
            net_error("%s:%d: more than %d addresses", path, lineno, MAX_ADDRS);
            return -1;
        }
        ifc->addr[ifc->naddrs] = addr;
        ifc->prefix[ifc->naddrs++] = prefix;
    } else if (strcmp(key, "gateway") == 0) {
        int *have;

        if (net_parse_addr(value, &addr) < 0) {
            net_error("%s:%d: %s: not an address", path, lineno, value);
            return -1;
        }
        have = addr.family == AF_INET ? &ifc->have_gw4 : &ifc->have_gw6;
        if (*have) {
            net_error("%s:%d: a second %s gateway", path, lineno,
                      addr.family == AF_INET ? "IPv4" : "IPv6");
            return -1;
        }
        *have = 1;
        if (addr.family == AF_INET)
            ifc->gw4 = addr;
        else
            ifc->gw6 = addr;
    } else if (strcmp(key, "nameserver") == 0) {
        if (net_parse_addr(value, &addr) < 0) {
            net_error("%s:%d: %s: not an address", path, lineno, value);
            return -1;
        }
        if (conf->nns == MAX_NAMESERVERS) {
            net_error("%s:%d: more than %d nameservers", path, lineno, MAX_NAMESERVERS);
            return -1;
        }
        conf->ns[conf->nns++] = addr;
    } else {
        net_error("%s:%d: unknown key '%s'", path, lineno, key);
        return -1;
    }
    return 0;
}

/* Read a whole small file, refusing an untrusted one when running as root. */
static int read_file(const char *path, char *buf, size_t size)
{
    struct stat st;
    size_t len = 0;
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);

    if (fd < 0) {
        net_error("%s: %s", path, strerror(errno));
        return -1;
    }
    if (fstat(fd, &st) < 0 || !S_ISREG(st.st_mode)) {
        net_error("%s: not a regular file", path);
        (void)close(fd);
        return -1;
    }
    if (geteuid() == 0 && (st.st_uid != 0 || (st.st_mode & 022) != 0)) {
        net_error("%s: refusing a file not owned by root or writable by others", path);
        (void)close(fd);
        return -1;
    }
    for (;;) {
        ssize_t n = read(fd, buf + len, size - 1 - len);

        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0) {
            net_error("%s: %s", path, strerror(errno));
            (void)close(fd);
            return -1;
        }
        if (n == 0)
            break;
        len += (size_t)n;
        if (len == size - 1) {
            net_error("%s: larger than %zu bytes", path, size - 1);
            (void)close(fd);
            return -1;
        }
    }
    (void)close(fd);
    if (memchr(buf, '\0', len) != NULL) {
        net_error("%s: contains a NUL byte", path);
        return -1;
    }
    buf[len] = '\0';
    return 0;
}

static int load_file(struct net_conf *conf, const char *dir, const char *file)
{
    static char data[MAX_FILE];
    char path[512];
    struct iface_conf *ifc;
    size_t stem = strlen(file) - 5; /* without ".conf" */
    char *line;
    char *next;
    int lineno = 0;

    if (stem == 0 || stem >= IF_NAMESIZE) {
        net_error("%s/%s: the file name must be IFACE.conf", dir, file);
        return -1;
    }
    if (conf->nifaces == MAX_IFACES) {
        net_error("%s: more than %d interface files", dir, MAX_IFACES);
        return -1;
    }
    if ((size_t)snprintf(path, sizeof path, "%s/%s", dir, file) >= sizeof path) {
        net_error("%s/%s: path too long", dir, file);
        return -1;
    }
    if (read_file(path, data, sizeof data) < 0)
        return -1;
    ifc = &conf->iface[conf->nifaces++];
    memset(ifc, 0, sizeof *ifc);
    memcpy(ifc->name, file, stem);
    for (line = data; line != NULL; line = next) {
        next = strchr(line, '\n');
        if (next != NULL)
            *next++ = '\0';
        lineno++;
        if (strlen(line) > MAX_LINE) {
            net_error("%s:%d: line longer than %d bytes", path, lineno, MAX_LINE);
            return -1;
        }
        if (parse_line(conf, ifc, path, lineno, line) < 0)
            return -1;
    }
    if (ifc->dhcp && (ifc->naddrs > 0 || ifc->have_gw4 || ifc->have_gw6)) {
        net_error("%s: method = dhcp takes no address or gateway", path);
        return -1;
    }
    return 0;
}

static int load_config(struct net_conf *conf, const char *dir)
{
    char *names[MAX_IFACES + 1];
    int count = 0;
    int ret = 0;
    struct dirent *entry;
    DIR *d = opendir(dir);

    memset(conf, 0, sizeof *conf);
    if (d == NULL) {
        if (errno == ENOENT)
            return 0; /* no configuration: only lo */
        net_error("%s: %s", dir, strerror(errno));
        return -1;
    }
    while ((entry = readdir(d)) != NULL) {
        size_t len = strlen(entry->d_name);

        if (len < 5 || entry->d_name[0] == '.' ||
            strcmp(entry->d_name + len - 5, ".conf") != 0)
            continue;
        if (count == MAX_IFACES + 1) {
            net_error("%s: more than %d interface files", dir, MAX_IFACES);
            ret = -1;
            break;
        }
        names[count] = strdup(entry->d_name);
        if (names[count] == NULL) {
            net_error("out of memory");
            ret = -1;
            break;
        }
        count++;
    }
    (void)closedir(d);
    /* At most nine names: an insertion sort keeps the order deterministic. */
    for (int i = 1; i < count; i++) {
        for (int j = i; j > 0 && strcmp(names[j - 1], names[j]) > 0; j--) {
            char *t = names[j];

            names[j] = names[j - 1];
            names[j - 1] = t;
        }
    }
    for (int i = 0; i < count; i++) {
        if (ret == 0 && load_file(conf, dir, names[i]) < 0)
            ret = -1;
        free(names[i]);
    }
    return ret;
}

static void print_plan(const struct net_conf *conf)
{
    char text[INET6_ADDRSTRLEN];

    (void)printf("link lo up\n");
    for (int i = 0; i < conf->nifaces; i++) {
        const struct iface_conf *ifc = &conf->iface[i];

        (void)printf("link %s up\n", ifc->name);
        for (int a = 0; a < ifc->naddrs; a++)
            (void)printf("addr add %s/%d dev %s\n", net_addr_text(&ifc->addr[a], text),
                         ifc->prefix[a], ifc->name);
        if (ifc->have_gw4)
            (void)printf("route add default via %s dev %s\n", net_addr_text(&ifc->gw4, text),
                         ifc->name);
        if (ifc->have_gw6)
            (void)printf("route add default via %s dev %s\n", net_addr_text(&ifc->gw6, text),
                         ifc->name);
        if (ifc->dhcp)
            (void)printf("dhcp %s\n", ifc->name);
    }
    for (int i = 0; i < conf->nns; i++)
        (void)printf("nameserver %s\n", net_addr_text(&conf->ns[i], text));
}

int net_write_resolv(const struct slop_addr *ns, int count)
{
    char tmp[] = RESOLV_CONF ".slopnet";
    char text[INET6_ADDRSTRLEN];
    FILE *f;
    int ok = 1;

    (void)unlink(tmp);
    f = fopen(tmp, "wx");
    if (f == NULL)
        return -errno;
    ok &= fputs("# Written by slopnet\n", f) >= 0;
    for (int i = 0; i < count; i++)
        ok &= fprintf(f, "nameserver %s\n", net_addr_text(&ns[i], text)) > 0;
    if (fclose(f) != 0)
        ok = 0;
    if (!ok || chmod(tmp, 0644) < 0 || rename(tmp, RESOLV_CONF) < 0) {
        int saved = errno != 0 ? errno : EIO;

        (void)unlink(tmp);
        return -saved;
    }
    return 0;
}

static int step_failed(int ret, const char *what, const char *name)
{
    if (ret < 0 && ret != -EEXIST) {
        net_error("%s %s: %s", what, name, strerror(-ret));
        return 1;
    }
    return 0;
}

static int apply(const struct net_conf *conf)
{
    char text[INET6_ADDRSTRLEN];
    unsigned int lo = if_nametoindex("lo");
    int failed = 0;

    if (lo == 0 || step_failed(net_link_set_up(lo, 1), "link up", "lo"))
        failed = 1;
    for (int i = 0; i < conf->nifaces; i++) {
        const struct iface_conf *ifc = &conf->iface[i];
        unsigned int index = net_ifindex(ifc->name);

        if (index == 0) {
            failed = 1;
            continue;
        }
        if (step_failed(net_link_set_up(index, 1), "link up", ifc->name)) {
            failed = 1;
            continue;
        }
        /* An existing address or route (EEXIST) means it is already configured. */
        for (int a = 0; a < ifc->naddrs; a++)
            failed |= step_failed(net_addr_change(1, &ifc->addr[a], ifc->prefix[a], index),
                                  "addr add", net_addr_text(&ifc->addr[a], text));
        if (ifc->have_gw4) {
            struct slop_addr any = { AF_INET, { 0 } };

            failed |= step_failed(net_route_change(1, &any, 0, &ifc->gw4, index, 0,
                                                   RTPROT_STATIC),
                                  "route add default via", net_addr_text(&ifc->gw4, text));
        }
        if (ifc->have_gw6) {
            struct slop_addr any = { AF_INET6, { 0 } };

            failed |= step_failed(net_route_change(1, &any, 0, &ifc->gw6, index, 0,
                                                   RTPROT_STATIC),
                                  "route add default via", net_addr_text(&ifc->gw6, text));
        }
    }
    if (conf->nns > 0)
        failed |= step_failed(net_write_resolv(conf->ns, conf->nns), "write", RESOLV_CONF);
    return failed ? NET_FAIL : NET_OK;
}

int cmd_up(int argc, char **argv)
{
    static struct net_conf conf;
    const char *dir = CONFIG_DIR;
    int dry_run = 0;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-n") == 0) {
            dry_run = 1;
        } else if (strcmp(argv[i], "-d") == 0 && i + 1 < argc) {
            dir = argv[++i];
        } else {
            return net_usage(UP_USAGE);
        }
    }
    if (load_config(&conf, dir) < 0)
        return NET_FAIL;
    if (dry_run) {
        print_plan(&conf);
        return net_flush_stdout();
    }
    return apply(&conf);
}

int net_config_dhcp_iface(char *name, size_t size)
{
    static struct net_conf conf;
    int found = 0;

    if (load_config(&conf, CONFIG_DIR) < 0)
        return -1;
    for (int i = 0; i < conf.nifaces; i++) {
        if (!conf.iface[i].dhcp)
            continue;
        if (found++) {
            net_error("more than one interface has method = dhcp; name one");
            return -1;
        }
        (void)snprintf(name, size, "%s", conf.iface[i].name);
    }
    return found;
}
