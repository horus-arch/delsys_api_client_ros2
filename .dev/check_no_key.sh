#!/bin/bash
# Finds a key or a licence of Delsys before it gets into git. It says the file, never the text.
#
#   .dev/check_no_key.sh         every file that git has, or would take
#   .dev/check_no_key.sh FILES   only these: pre-commit gives them
#
# The same file is in delsys_api_client and delsys_api_client_ros2.
set -euo pipefail

# A name that only such a file has. LICENSE without an ending is the licence of this package.
names='(^|/)[^/]*(key|licen[cs]e)[^/]*\.(txt|xml|pem|key)$|\.(lic|key)$'
# The first and the last part of a licence, or 60 letters without a space that mix large, small and
# digits: so are a key and a signature. Names of folders have no digits, checksums no large letters.
texts='<(License|Signature)>'
texts+='|(?<![\w+/])(?=[A-Za-z+/]*[0-9])(?=[a-z0-9+/]*[A-Z])(?=[A-Z0-9+/]*[a-z])[A-Za-z0-9+/]{60}'

files=("$@")
if [ $# -eq 0 ]; then
    cd "$(git -C "$(dirname "$0")" rev-parse --show-toplevel)"
    mapfile -d '' files < <(git ls-files -z --cached --others --exclude-standard)
fi

found=0
for file in "${files[@]}"; do
    [ -f "$file" ] || continue
    [[ $file != *.dev/check_no_key.sh ]] || continue  # it has the words that it looks for
    if grep -qiE "$names" <<<"$file" || grep -qIP "$texts" "$file"; then
        echo "$file: this looks like a key or a licence of Delsys" >&2
        found=1
    fi
done

if [ $found -ne 0 ]; then
    echo "Keep both in files outside of every repository, and write only their names into the settings." >&2
fi
exit $found
