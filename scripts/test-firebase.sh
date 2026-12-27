#!/bin/bash
set -euo pipefail
# Runs the Firebase tests against local emulators. Needs Java 25+ and Node, but no Firebase account.
# Run ./scripts/run-tests.sh first to build the tests.

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
TESTS="$ROOT/build/linux-debug/point_collector_tests"
if [ ! -x "$TESTS" ]; then
    echo "Tests are not built. Run ./scripts/run-tests.sh first." >&2
    exit 1
fi
cd "$ROOT"

# The emulators need Java 25, which is often installed without being the default.
java_major() {
    "$1" -version 2>&1 | sed -n 's/.*version "\([0-9]*\).*/\1/p' | head -n 1
}
if [ "$(java_major java || true)" -lt 25 ] 2>/dev/null || ! command -v java >/dev/null; then
    for java in /usr/lib/jvm/*/bin/java; do
        if [ -x "$java" ] && [ "$(java_major "$java")" -ge 25 ]; then
            JAVA_HOME="$(dirname "$(dirname "$java")")"
            export JAVA_HOME PATH="$JAVA_HOME/bin:$PATH"
            break
        fi
    done
fi

# A demo- project never touches real Firebase services.
QT_QPA_PLATFORM=offscreen npx -y firebase-tools@latest emulators:exec \
    --project demo-point-collector --only auth,firestore \
    "'$TESTS' --gtest_filter='FirebaseEmulatorTest.*'"
