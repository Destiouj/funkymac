#!/bin/sh
set -eu
sed -n 's/^#define FUNKYMAC_VERSION "\([^"]*\)"/\1/p' "$(dirname "$0")/../src/macos9/version.h"
