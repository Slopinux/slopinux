# slopuser reference

These documents are about five programs. Each has a directory of its own:

| Program | Directory | What it is |
|---|---|---|
| `getty` | `getty/` | the prompt on a console; starts `login` |
| `login` | `login/` | checks a password and opens the session |
| `login-verify` | `login-verify/` | checks a password for the graphical login (below) |
| `passwd` | `passwd/` | changes a password; the only program that is installed setuid root |
| `slopuser` | `slopuser/` | the account tool, for root only |

Their design is in [DECISIONS.md](DECISIONS.md), their state in [STATUS.md](STATUS.md) and their
tests in [TESTING.md](TESTING.md). What they share is the library
[slopauth](../slopauth/STATUS.md). The rest of this file describes what other packages rely on.

## login-verify

`/bin/login-verify` checks one password for a graphical login (D-239 in
[DECISIONS.md](../DECISIONS.md), with the security review). `slopgfx` starts it. Its source is
`login-verify/login-verify.c`.

| | |
|---|---|
| Path | `/bin/login-verify`, mode 0755, not setuid |
| Caller | real and effective user ID 0, no arguments. The program needs no environment |
| Request, descriptor 0 | name, zero byte, password, zero byte, end of file. At most 256 and 128 bytes without the zero bytes |
| Answer, descriptor 1 | eight bytes: user ID and group ID, 32 bits each, little-endian. Both zero for a refusal |
| Exit status 0 | accepted; the answer has the IDs |
| Exit status 1 | refused; the answer is zero. It comes at once, and the program ends two seconds later |
| Exit status 2 | nothing checked and no answer: wrong caller, an argument or a malformed request. Also if the answer to an accepted login could not be written |

Every refusal looks the same to the caller; only the journal has the reason. User ID 0 and
65534, group ID 0, accounts with another shell than `/bin/slopsh` and accounts that must change
their password are refused. The caller must accept nothing but these answers, and must itself
take the IDs, check them and drop its privileges.

### Changing the interface

The interface is everything in the table and which accounts are refused. It connects two
packages that are released from two repositories: `slopuser` here, which has `login-verify`, and `slopgfx`, when it has moved.

- **Who:** it belongs to this repository. A change needs a new decision in
  [DECISIONS.md](../DECISIONS.md) that amends D-239, with a security review, and the owner's
  approval. `slopgfx` never changes its side first.
- **How:** in this order.
  1. A pull request here with the decision, `login-verify.c`, its tests and this file.
  2. A pull request for `slopgfx` with `login.c`, `tests/slopgfx/login.py` and
     [its description](../slopgfx/README.md#the-password-check).
  3. Release both packages, and take both into the images in one pull request, in which
     `make run-test-gfx` passes with the two together.
- **If they do not match,** every graphical login is refused; console login still works. So
  never publish only one of the two.

Tests of this side: `login-verify-test`, `slopuser-auth-test-run` and `run-test-login` ([TESTING.md](TESTING.md)). Changes
that leave the interface as it is, such as a fix in the password check, need only a release of
`slopuser`.
