#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 David Christensen
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Extracts every translatable string into po/kalamus.pot, then updates each
# translation (po/<language>/kalamus.po) with new and changed strings.
#
#   scripts/update-translations.sh          # refresh the template and all translations
#   scripts/update-translations.sh de       # ...and start po/de/kalamus.po if it's missing
#
# Needs xgettext, msgmerge and msginit (the gettext package) and python3.
set -euo pipefail

cd "$(dirname "$0")/.."
pot=po/kalamus.pot
mkdir -p po

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

# Menu and toolbar titles from the XMLGUI file, as i18n() calls xgettext can read
# (what KDE's extractrc does).
# Each call sits on the same line as its <text> in the .rc file, so the template's
# source references point at the right line.
python3 - src/kalamusui.rc > "$tmp/rc.cpp" <<'EOF'
import html
import re
import sys
lines = open(sys.argv[1], encoding='utf-8').read().split('\n')
out = [''] * len(lines)
for number, line in enumerate(lines):
    for match in re.finditer(r'<text(?:\s+context="([^"]*)")?\s*>([^<]*)</text>', line):
        context, text = match.group(1), html.unescape(match.group(2)).strip()
        if not text:
            continue
        quoted = text.replace('\\', '\\\\').replace('"', '\\"')
        call = f'i18nc("{html.unescape(context)}", "{quoted}");' if context else f'i18n("{quoted}");'
        out[number] = (out[number] + ' ' + call).strip()
print('\n'.join(out))
EOF

find src -name '*.cpp' -o -name '*.h' | sort > "$tmp/files"
echo "$tmp/rc.cpp" >> "$tmp/files"

xgettext --from-code=UTF-8 --language=C++ --kde --c++ \
    --package-name=kalamus \
    --msgid-bugs-address=https://github.com/shorawitz/kalamus/issues \
    --copyright-holder="the Kalamus authors" \
    --add-comments=i18n --sort-by-file --no-wrap \
    -ci18n \
    -ki18n:1 -ki18nc:1c,2 -ki18np:1,2 -ki18ncp:1c,2,3 \
    -kki18n:1 -kki18nc:1c,2 -kki18np:1,2 -kki18ncp:1c,2,3 \
    -kxi18n:1 -kxi18nc:1c,2 -kxi18np:1,2 -kxi18ncp:1c,2,3 \
    -kkxi18n:1 -kkxi18nc:1c,2 -kkxi18np:1,2 -kkxi18ncp:1c,2,3 \
    -kI18N_NOOP:1 -kI18NC_NOOP:1c,2 \
    --files-from="$tmp/files" -o "$tmp/kalamus.pot"

# The temporary rc.cpp path changes every run; name the real source instead.
sed "s|$tmp/rc.cpp|src/kalamusui.rc|g" "$tmp/kalamus.pot" > "$pot"
echo "$pot: $(grep -c '^msgid "..*"' "$pot") strings"

# Start a new language if one was named.
if [[ $# -gt 0 ]]; then
    lang=$1
    if [[ ! -f po/$lang/kalamus.po ]]; then
        mkdir -p "po/$lang"
        msginit --no-translator --no-wrap --locale="$lang" --input="$pot" --output-file="po/$lang/kalamus.po"
    fi
fi

for po in po/*/kalamus.po; do
    [[ -f $po ]] || continue
    msgmerge --quiet --update --backup=none --no-wrap "$po" "$pot"
    echo "$po: $(msgfmt --statistics -o /dev/null "$po" 2>&1)"
done
