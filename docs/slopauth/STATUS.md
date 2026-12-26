# slopauth status

Only verified facts, current state only: replace outdated text, do not add a log
(AGENTS.md §2). `slopauth` is the library that `getty`, `login`, `login-verify`, `passwd` and
`slopuser` share: it checks passwords, applies the login policy, limits the attempts and writes the
account files (D-266 item 5, D-270). Its interface is `slopauth/include/slopauth.h`. The decisions
about this code are still in [slopuser's file](../slopuser/DECISIONS.md), and its tests are
[slopuser's tests](../slopuser/TESTING.md).

## In progress

| Agent / model | Since | Task |
|---|---|---|

## State

- **State:** SYSTEM-TESTED (as part of the five programs)
- **Implemented:** `libslopauth.a` and its UBSan build from `slopauth/src/`: `auth.c` (password hash,
  aging, reading a password, dropping privileges, journal entry), `login-policy.c`
  (`login_verify`), `attempts.c` (the limit of D-194), `db.c` (the writer of the account files,
  D-083) and `name.c` (the rule for an account name). Also built by slopcc
- **Missing:** independent review. It gets no repository and no package of its own: it moves with
  the account programs to that of `slopuser` (D-271)
- **Builds:** ok 2026-12-25 (GCC, UBSan and slopcc; no test-only hook in any of the libraries)
- **Tests:** 2026-12-25: `slopuser-test`, `passwd-test` and `slopuser-auth-test` pass in the GCC and the
  slopcc build, the first two also with UBSan traps. In QEMU `run-test-login` (136 checks),
  `run-test-stage6-system` (54), `run-test-stage6-crash` (93), `run-test-gfx` (391) and
  `run-test-passwd-lock` (227) pass
- **Known problems:** those of [slopuser](../slopuser/STATUS.md#known-issues)

## Known issues

- sloplibc's readers of the account files have the rule for a name once more
  (`sloplibc/src/userdb.c`). It accepts the same names. D-270 leaves open where the one place is.

## Next tasks

1. Prepare the repository `slopuser` with the five programs and this library
   ([the order](../DECENTRALIZATION.md#the-order), item 5).
