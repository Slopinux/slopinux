# Rules for AI agents

This repository holds one component of Slopinux. Read the
[rules of the main repository](https://github.com/Slopinux/slopinux/blob/main/AGENTS.md)
first. They apply here too: originality, dependencies, the ELF audit, honest results, commit
credits and host safety. What is different here:

- The status, tests and decisions of this component are in `docs/@COMPONENT@/`. New decisions
  are numbered `@COMPONENT@-NNN`. Whole-system matters stay in the main repository.
- Before you finish, run `make check`, `make run-tests` and `make release`.
- `sdk/` is unpacked from the archive that `sdk.lock` pins. Never edit it. The build rules, the
  audit and the shared CI are changed in the main repository and arrive with a new SDK.
- Every program and library has its own repository, or will get one
  ([the table](https://github.com/Slopinux/slopinux/blob/main/docs/DECENTRALIZATION.md#the-repository-of-each-program)).
  Fix a library such as `sloplibc` in its repository, or in the main repository as long as the
  table says that it has none, never in a copy. If a change needs several repositories, link the
  pull requests and test the candidate files together before anything is released.
- `make release` prepares unsigned files. Never sign or publish a release: an owner does that,
  with the shared [spam-tools](https://github.com/Slopinux/spam-tools). Add no script, credential
  or CI job here that uploads to the official SPAM repository.
