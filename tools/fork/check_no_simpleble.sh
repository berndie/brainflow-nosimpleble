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
refs=$(git grep -n -I -i -E 'third_party/SimpleBLE|simplecble|simpleble-c|simpleble-bridge|simpledroidbridge|STATIC_SIMPLEBLE' -- \
    'CMakeLists.txt' '*.cmake' '.github/**' 'tools/**' '*.py' '*.java' '*.xml' '*.cs' '*.csproj' '*.jl' '*.m' '*.toml' '*.json' '*.ts' '*.rs' '*.swift' \
    ':!tools/fork/check_no_simpleble.sh' ':!tools/fork/sync_upstream.sh' ':!src/ble/**' ':!.github/workflows/fork_*.yml' 2>/dev/null |
    sed -E 's/-ithird_party\/SimpleBLE//g' | grep -i -E 'third_party/SimpleBLE|simplecble|simpleble-c|simpleble-bridge|simpledroidbridge|STATIC_SIMPLEBLE')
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
