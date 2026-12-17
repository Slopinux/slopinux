#ifndef SLOP_ENV_H
#define SLOP_ENV_H

/* Internal environment access. Borrow only while holding slop_env_mutex. */
char *slop_getenv_locked(const char *name);
void slop_env_child_locked(void);
void slop_env_thread_exit(void);

#endif
