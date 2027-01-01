#!/bin/sh
# brainflow-nosimpleble guard. Fails if SimpleBLE (BUSL-1.1) or a build reference to it came back, e.g. through a merge from
# upstream BrainFlow. The only allowed "simplecble" headers are the fork's compatibility shims
# in src/ble/compat, which contain no SimpleBLE code.
set -u
cd "$(dirname "$0")/../.." || exit 1
status=0

if [ -e third_party/SimpleBLE ]; then
    echo "error: third_party/SimpleBLE exists; delete it (git rm -r third_party/SimpleBLE)"
    status=1
fi

# Build files and workflows must not build, link or package SimpleBLE (cppcheck -i excludes are fine).
pattern='third_party/SimpleBLE|simplecble|simpleble-c|simpleble-bridge|simpledroidbridge|STATIC_SIMPLEBLE'
# Workflow steps whose condition requires SimpleBLE to be present are allowed: with
# third_party/SimpleBLE deleted (checked above) they never run. Keeping upstream's steps and only
# changing their if: line keeps merges from upstream small. A step's leading comments belong to it.
workflow_refs() {
    git ls-files -- '.github/workflows/*.yml' '.github/workflows/*.yaml' ':!.github/workflows/fork_*.yml' |
    while IFS= read -r file; do
        awk -v file="$file" '
            function flush(upto,   i) {
                if (!exempt)
                    for (i = 1; i <= upto; i++) print file ":" num[i] ":" text[i]
                exempt = 0
            }
            function keep_from(first,   i, j) {
                j = 0
                for (i = first; i <= n; i++) { j++; num[j] = num[i]; text[j] = text[i] }
                n = j
            }
            {
                line = $0
                match(line, /^[[:space:]]*/)
                indent = RLENGTH
                is_comment = (line ~ /^[[:space:]]*(#|$)/)
                is_item = (line ~ /^[[:space:]]*- /)
                if (!is_comment && (is_item || (in_step && indent <= step_indent))) {
                    # comments right before this line start the next block
                    first = comments ? comments : n + 1
                    flush(first - 1)
                    keep_from(first)
                    in_step = is_item
                    step_indent = indent
                }
                n++; num[n] = NR; text[n] = line
                if (is_comment) { if (!comments) comments = n } else comments = 0
                if (in_step && line ~ /^[[:space:]]*(- )?if:.*hashFiles\(.third_party\/SimpleBLE\//) exempt = 1
            }
            END { flush(n) }
        ' "$file"
    done
}
refs=$({
    git grep -n -I -i -E "$pattern" -- \
        'CMakeLists.txt' '*.cmake' '.github/**' 'tools/**' '*.py' '*.java' '*.xml' '*.cs' '*.csproj' '*.jl' '*.m' '*.toml' '*.json' '*.ts' '*.rs' '*.swift' \
        ':!tools/fork/check_no_simpleble.sh' ':!tools/fork/sync_upstream.sh' ':!src/ble/**' ':!.github/workflows/*.yml' ':!.github/workflows/*.yaml' 2>/dev/null
    workflow_refs
} | sed -E 's/-ithird_party\/SimpleBLE//g' | grep -i -E "$pattern")
if [ -n "$refs" ]; then
    echo "error: references to SimpleBLE in build or packaging files:"
    echo "$refs"
    status=1
fi

# Sources may include only the compat headers this fork provides.
for header in $(git grep -h -o -I -E '#include [<"]simplecble/[a-z_]+\.h[>"]' -- 'src/**' 'cpp_package/**' | sed -E 's/.*simplecble\/([a-z_]+\.h).*/\1/' | sort -u); do
    if [ ! -f "src/ble/compat/simplecble/$header" ]; then
        echo "error: sources include simplecble/$header, which src/ble/compat does not provide (upstream added a SimpleBLE API this fork must map)"
        git grep -n "simplecble/$header" -- 'src/**' 'cpp_package/**'
        status=1
    fi
done

[ $status -eq 0 ] && echo "no SimpleBLE found"
exit $status
