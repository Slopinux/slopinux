# Variables of spam. The top Makefile reads every vars.mk before any rules.mk.

# SPAM (Stage 8, docs/spam/README.md): the library crate `spam` and its test programs.
SPAM_RLIB := $(LIBDIR)/libspam.rlib

# The C helper of the build sandbox's tests.
SANDBOX_PROBE := $(BIN)/sandbox-probe
SANDBOX_PROBE_OBJ := $(OBJ)/tests/spam/sandbox-probe.o
SANDBOX_PROBE_AUDIT := $(BUILD)/.audit-sandbox-probe

# What the test images need from other components. Here these have defined the names already;
# in spam's own repository settings.mk makes the files, mostly from the SDK's test image.
SLOPHELLO_AUDIT ?= $(BUILD)/.audit-slophello
SLOPSH_AUDIT    ?= $(BUILD)/.audit-slopsh
SLOPBOX_AUDIT   ?= $(BUILD)/.audit-slopbox
SLOPNET_AUDIT   ?= $(BUILD)/.audit-slopnet
NET_KMODS       ?= $(BUILD)/kmods-net
