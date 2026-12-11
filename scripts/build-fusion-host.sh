#!/usr/bin/env bash
# Rebuilds module/fusion-host.jar from module/tools/FusionHost.java.
#
# The jar is committed, so installing the helper never needs this. Run it only
# after changing the source. It needs a JDK and an Android SDK: any platform
# from 35 on for android.jar, and any build-tools release for d8.
#
#   ANDROID_HOME=~/Android/Sdk scripts/build-fusion-host.sh
set -euo pipefail

root=$(cd "$(dirname "$0")/.." && pwd)
sdk="${ANDROID_HOME:-${ANDROID_SDK_ROOT:-$HOME/Android/Sdk}}"

android_jar=$(ls -d "$sdk"/platforms/android-3[5-9]*/android.jar 2>/dev/null | sort -V | tail -1)
d8=$(ls "$sdk"/build-tools/*/d8 2>/dev/null | sort -V | tail -1)
if [[ -z "${android_jar}" || -z "${d8}" ]]; then
  echo "Need an Android SDK with a platform from 35 on and build-tools. Set ANDROID_HOME." >&2
  exit 1
fi

work=$(mktemp -d)
trap 'rm -rf "${work}"' EXIT
mkdir -p "${work}/classes" "${work}/dex"

javac -nowarn -source 8 -target 8 -bootclasspath "${android_jar}" -d "${work}/classes" \
    "${root}/module/tools/FusionHost.java"
"${d8}" --min-api 26 --output "${work}/dex" $(find "${work}/classes" -name '*.class')
rm -f "${root}/module/fusion-host.jar"
(cd "${work}/dex" && zip -q -r "${root}/module/fusion-host.jar" classes.dex)

echo "built module/fusion-host.jar ($(wc -c <"${root}/module/fusion-host.jar") bytes)"
