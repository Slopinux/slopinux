# Variables of spam. The top Makefile reads every vars.mk before any rules.mk.

# SPAM (Stage 8, docs/spam/README.md): the library crate `spam` and its test programs.
SPAM_RLIB := $(LIBDIR)/libspam.rlib
# sloptls/rules.mk makes the second one; spam's rlib depends on it.
SLOPTLS_RLIB := $(LIBDIR)/libsloptls.rlib
