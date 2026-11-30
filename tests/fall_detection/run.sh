#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
bg_test_tmp=$(mktemp -d)
trap 'rm -rf "$bg_test_tmp"' EXIT
flags=(-std=c11 -Wall -Wextra -Werror -g -fsanitize=address,undefined -Ifirmware/include -Itests/fall_detection/include)
cc "${flags[@]}" tests/fall_detection/test_detector.c firmware/src/devices/imu_detection.c firmware/src/devices/imu_lsm6dso_fifo.c -o "$bg_test_tmp/detector"
"$bg_test_tmp/detector"
cc "${flags[@]}" tests/fall_detection/test_protocol.c firmware/src/communication/protocol.c -o "$bg_test_tmp/protocol"
"$bg_test_tmp/protocol"
