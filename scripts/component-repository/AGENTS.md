# Rules for AI agents

This repository holds one component of Slopinux. Read the
[rules of the main repository](https://github.com/Slopinux/slopinux/blob/main/AGENTS.md)
first. They apply here too: originality, dependencies, the ELF audit, honest results, commit
credits and host safety. What is different here:

- The status, tests and decisions of this component are in `docs/@COMPONENT@/`. New decisions
  are numbered `@COMPONENT@-NNN`. Whole-system matters stay in the main repository.
- Before you finish, run `make check`, `make run-tests` and `make release`.
- `sdk/` is unpacked from the archive that `sdk.lock` pins. Never edit it. A change that
  `sloplibc`, the build rules or the audit need is made in the main repository and arrives
  with a new SDK.
- Never sign or publish a release. An owner does that.
