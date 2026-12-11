#!/usr/bin/env sh
# Host-side unit test for lib/pod_core (no hardware, no Arduino).
# Usage: sh firmware/knee_pod_s3/test/host/run.sh
set -eu
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
POD=$(CDPATH= cd -- "$HERE/../../lib/pod_core" && pwd)
OUT="$HERE/build"
mkdir -p "$OUT"
CFLAGS="-std=c99 -Wall -Wextra -Wpedantic -Werror -O1 -g"

# Host test build only. Prefer ASan + UBSan, aborting on the first error. If the
# sanitizer runtimes are not installed, use UBSan traps, which need no runtime library.
printf 'int main(void) { return 0; }\n' > "$OUT/san_probe.c"
SAN_ASAN="-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer"
SAN_TRAP="-fsanitize=undefined -fsanitize-undefined-trap-on-error -fno-sanitize-recover=all"
if cc $SAN_ASAN "$OUT/san_probe.c" -o "$OUT/san_probe" >/dev/null 2>&1; then
    SAN="$SAN_ASAN"
    echo "sanitizers: ASan + UBSan"
elif cc $SAN_TRAP "$OUT/san_probe.c" -o "$OUT/san_probe" >/dev/null 2>&1; then
    SAN="$SAN_TRAP"
    echo "sanitizers: UBSan traps only (ASan runtime not installed)"
else
    SAN=""
    echo "sanitizers: none (no usable runtime)"
fi
rm -f "$OUT/san_probe" "$OUT/san_probe.c"

# The Wi-Fi sync test (test_wsync.c) runs AES-256-GCM through OpenSSL's libcrypto (the pod
# uses mbedTLS); HMAC-SHA256 runs through pod_wsync.c's pure C code and OpenSSL (the pod uses mbedTLS). Needs the OpenSSL headers.
cc $CFLAGS $SAN -I "$POD/include" -I "$HERE" "$POD/src/pod_core.c" "$POD/src/pod_wsync.c" \
    "$HERE/test_pod_core.c" "$HERE/test_wsync.c" "$HERE/gcm_openssl.c" -lcrypto -lm \
    -o "$OUT/test_pod_core"
"$OUT/test_pod_core"
