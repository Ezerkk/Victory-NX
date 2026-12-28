# SPDX-License-Identifier: GPL-2.0-or-later
# The version, for the two build.sh of the Switch: `number` is what the console shows, `version` also says the commit.
number=$(< version.txt)
version="$number ($(git describe --always --dirty --exclude='*' 2>/dev/null || echo "sem git"))"
