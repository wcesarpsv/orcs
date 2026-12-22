#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
python3 -m pytest -q tests
check_dir=$(mktemp -d)
trap 'rm -rf "$check_dir"' EXIT
for test_name in protocol_test time_protocol_test; do
    c++ -std=c++17 -Wall -Wextra -Werror -fsanitize=address,undefined -Ioverlay/src/modules "tests/${test_name}.cpp" -o "$check_dir/$test_name"
    ASAN_OPTIONS=detect_leaks=0 "$check_dir/$test_name"
done
c++ -std=c++17 -Wall -Wextra -fsanitize=address,undefined -Itests/stubs -Ioverlay/src/modules overlay/src/modules/JackpotBridgeModule.cpp tests/bridge_boot_test.cpp -o "$check_dir/bridge_boot_test"
ASAN_OPTIONS=detect_leaks=0 "$check_dir/bridge_boot_test"

c++ -std=c++17 -Wall -Wextra -fsanitize=address,undefined -Itests/stubs -Ioverlay/src/modules overlay/src/modules/JackpotBridgeModule.cpp tests/retention_test.cpp -o "$check_dir/retention_test"
ASAN_OPTIONS=detect_leaks=0 "$check_dir/retention_test"
