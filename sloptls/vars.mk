# Variables of sloptls. The top Makefile reads every vars.mk before any rules.mk.

# sloptls (Stage 8 #13 part 3, D-115): the library, which spam links too.
SLOPTLS_RLIB := $(LIBDIR)/libsloptls.rlib

# Part 4 (D-117): the same crate compiled with --cfg sloptls_test_hooks, which adds the
# test-only entry points of sloptls/src/hooks.rs (injected random bytes, replaying RFC
# 8448's recorded ClientHellos, replacing the certificate check, setting sequence
# numbers). Only sloptls-trace (and its UBSan build) and sloptls-fuzz link it; the
# production rlib has none of it: scripts/tests/sloptls-hooks-probe.py compiles a
# use of every item gated by the cfg against both rlibs and requires it to fail against
# the production one (sloptls-hooks-probe in rules.mk).
SLOPTLS_HOOKS_RLIB := $(LIBDIR)/hooks/libsloptls.rlib
