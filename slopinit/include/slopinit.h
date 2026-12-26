#ifndef SLOPINIT_H
#define SLOPINIT_H

/*
 * The protocols of slopinit, PID 1: the control of services (D-019) and the readiness of
 * a service (D-052). slopinit owns this file: no other program writes them out again
 * (D-266).
 *
 * They have no version number. They only grow: what is valid today keeps its meaning,
 * and slopinit is released first, because it refuses a request or argument that it does
 * not know. Something incompatible gets a new first word. A client ignores lines and
 * fields that it does not know; new ones come after the others.
 * tests/slopinit/control-messages.c keeps requests that every later slopinit must accept, and
 * slopctl's tests answers that every later slopctl must understand.
 *
 * Control: a root-only Unix stream socket. One request per connection, one line of at
 * most SLOPINIT_CONTROL_LINE_MAX - 1 bytes with the newline:
 *   LIST
 *   STATUS NAME
 *   START NAME | STOP NAME | RESTART NAME
 *   ENABLE NAME [NOW]        NOW starts the unit too
 *   DISABLE NAME
 *   RELOAD [NAME]            reads the unit files again
 *   POWEROFF | REBOOT
 *
 * slopinit answers and closes the connection. The answer is one of:
 *   ERR <message>\n
 *   OK\n                     START STOP RESTART ENABLE DISABLE POWEROFF REBOOT
 *   OK\n<lines>END\n         LIST STATUS RELOAD
 * The lines of LIST, separated by tabs, one for each unit:
 *   <name> <state> enabled|disabled <pid> <description>
 * of STATUS:
 *   name=, state=, enabled=yes|no, pid=, exit=, description=
 * and of RELOAD, separated by a tab, one for each unit:
 *   <name> started|stopped|restarted|unchanged|failed
 * pid is 0 for a unit that does not run, and exit is a wait status. state is stopped,
 * starting, running, exited, failed, restarting or stopping.
 *
 * Readiness: a unit with type = notify finds the path of a Unix stream socket in the
 * environment variable SLOPINIT_NOTIFY_ENV. When it is ready, it connects and sends the
 * line SLOPINIT_NOTIFY_READY. slopinit ignores other lines and does not answer.
 */

#define SLOPINIT_CONTROL_SOCKET "/run/slop/control.sock"
#define SLOPINIT_CONTROL_LINE_MAX 512

#define SLOPINIT_NOTIFY_ENV "NOTIFY_SOCKET"
#define SLOPINIT_NOTIFY_READY "READY=1"

#endif
