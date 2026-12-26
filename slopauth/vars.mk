# Variables of slopauth. The top Makefile reads every vars.mk before any rules.mk.

# The library that getty, login, login-verify, passwd and slopuser share (D-266, D-270).
SLOPAUTH_OBJS := $(OBJ)/slopauth/src/attempts.o $(OBJ)/slopauth/src/auth.o \
                 $(OBJ)/slopauth/src/db.o $(OBJ)/slopauth/src/login-policy.o \
                 $(OBJ)/slopauth/src/name.o
SLOPAUTH_LIB := $(LIBDIR)/libslopauth.a
SLOPAUTH_UBSAN_OBJS := $(patsubst $(OBJ)/%,$(OBJ)/ubsan/%,$(SLOPAUTH_OBJS))
SLOPAUTH_UBSAN_LIB := $(LIBDIR)/libslopauth-ubsan.a
