#!/bin/slopsh
# slopsh-version: 1
greeting='hello from Slopsh'
printf '%s: [%s]\n' "$greeting" "$1"
export SLOPSH_SMOKE="$greeting"
env
exit 19
