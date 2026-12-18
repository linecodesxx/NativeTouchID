#!/bin/bash
set -euo pipefail

DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT_DIR="${DIR}/build/tests"
mkdir -p "${OUT_DIR}"

/usr/bin/clang++ -std=c++17 -Wall -Wextra -Werror -I "${DIR}" \
    "${DIR}/Tests/gxfp5130_proto_tests.cpp" \
    "${DIR}/NativeTouchID/daemon/sensors/gxfp5130/gxfp5130_proto.cpp" \
    -o "${OUT_DIR}/gxfp5130_proto_tests"

/usr/bin/clang++ -std=c++17 -Wall -Wextra -Werror -I "${DIR}" \
    "${DIR}/Tests/gxfp5130_tls_tests.cpp" \
    "${DIR}/NativeTouchID/daemon/transport/ntid_tls_psk.cpp" \
    -framework Security \
    -o "${OUT_DIR}/gxfp5130_tls_tests"

"${OUT_DIR}/gxfp5130_proto_tests"
"${OUT_DIR}/gxfp5130_tls_tests"
