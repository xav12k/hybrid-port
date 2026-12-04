#!/usr/bin/env bash
# Stage 4a: test the launcher's settings and folder-check logic (plain Java, no Android needed).
set -euo pipefail
cd "$(dirname "$0")/.."
rm -rf build/jt && mkdir -p build/jt
javac -d build/jt app/src/main/java/com/shadowxavier/hybrid/HybridConfig.java \
  app/src/main/java/com/shadowxavier/hybrid/FolderCheck.java tests/ConfigTest.java
java -cp build/jt ConfigTest
echo "STAGE 4a OK"
