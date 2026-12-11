#!/usr/bin/env bash
# Build, test, sign, and checksum the helper module and app release artifacts.
#
# Usage:
#   scripts/package-release.sh [OUT_DIR]
#
# OUT_DIR defaults to the repository's dist directory. Signing uses an existing
# external keystore; this script never creates one.

set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd -P)"

usage() {
  cat <<'EOF'
Usage: scripts/package-release.sh [OUT_DIR]

Run the full test suite, build the arm64 helper module and release APK, sign
the APK with an external keystore, and write SHA256SUMS plus release.lock
metadata. OUT_DIR defaults to the repository's dist directory.

Environment overrides:
  NDK                         Android NDK directory
  ANDROID_BUILD_TOOLS         Android build-tools directory
  ANDROID_HOME                Android SDK directory
  TOOLBOX_KEYSTORE            Release keystore path
  TOOLBOX_KEYSTORE_PASSFILE   Keystore and key password file
  TOOLBOX_KEY_ALIAS           Key alias (default: toolbox)
EOF
}

case "${1:-}" in
  -h|--help)
    usage
    exit 0
    ;;
  --*)
    printf 'Unknown option: %s\n' "$1" >&2
    usage >&2
    exit 2
    ;;
esac
if [[ $# -gt 1 ]]; then
  usage >&2
  exit 2
fi

out_dir=${1:-${root}/dist}
mkdir -p "${out_dir}"
out_dir="$(cd "${out_dir}" && pwd)"

mapfile -t module_versions < <(sed -n 's/^version=//p' "${root}/module/module.prop")
if [[ ${#module_versions[@]} -ne 1 || -z "${module_versions[0]}" ]]; then
  echo "module/module.prop must contain exactly one nonempty version= entry" >&2
  exit 1
fi
module_version=${module_versions[0]}
version=${module_version#v}
if [[ -z "${version}" || ! "${version}" =~ ^[0-9]{2}\.[0-9]{1,2}\.[0-9]+$ ]]; then
  printf 'Invalid module version: %s\n' "${module_version}" >&2
  exit 1
fi

mapfile -t app_versions < <(
  sed -n 's/^[[:space:]]*versionName = "\([^"]*\)".*/\1/p' "${root}/app/build.gradle.kts"
)
if [[ ${#app_versions[@]} -ne 1 || -z "${app_versions[0]}" ]]; then
  echo "app/build.gradle.kts must contain exactly one versionName" >&2
  exit 1
fi
if [[ "${app_versions[0]}" != "${version}" ]]; then
  printf 'Version mismatch: module is %s, app versionName is %s\n' \
    "${version}" "${app_versions[0]}" >&2
  exit 1
fi

for tool in cmake ctest python3 realpath zip unzip sha256sum; do
  if ! command -v "${tool}" >/dev/null 2>&1; then
    printf 'Required tool not found: %s\n' "${tool}" >&2
    exit 1
  fi
done

NDK="${NDK:-${HOME}/Android/Sdk/ndk/29.0.14206865}"
if [[ ! -f "${NDK}/build/cmake/android.toolchain.cmake" ]]; then
  printf 'NDK toolchain not found at %s. Set NDK to your NDK directory.\n' "${NDK}" >&2
  exit 1
fi

if [[ -n "${ANDROID_BUILD_TOOLS:-}" ]]; then
  build_tools=${ANDROID_BUILD_TOOLS}
else
  build_tools_root="${ANDROID_HOME:-${HOME}/Android/Sdk}/build-tools"
  newest=$(
    for candidate in "${build_tools_root}"/*; do
      [[ -d "${candidate}" ]] || continue
      printf '%s\n' "${candidate##*/}"
    done | sort -V | tail -n 1
  )
  if [[ -z "${newest}" ]]; then
    printf 'No Android build-tools found under %s\n' "${build_tools_root}" >&2
    exit 1
  fi
  build_tools=${build_tools_root}/${newest}
fi
zipalign=${build_tools}/zipalign
apksigner=${build_tools}/apksigner
if [[ ! -x "${zipalign}" || ! -x "${apksigner}" ]]; then
  printf 'zipalign and apksigner must be executable in %s\n' "${build_tools}" >&2
  exit 1
fi

keystore=${TOOLBOX_KEYSTORE:-${XDG_DATA_HOME:-${HOME}/.local/share}/onexplayer-sugar-1-toolbox/release.keystore}
passfile=${TOOLBOX_KEYSTORE_PASSFILE:-${keystore}.pass}
alias=${TOOLBOX_KEY_ALIAS:-toolbox}
if [[ ! -f "${keystore}" || ! -f "${passfile}" ]]; then
  [[ -f "${keystore}" ]] || printf 'Release keystore is missing: %s\n' "${keystore}" >&2
  [[ -f "${passfile}" ]] || printf 'Release password file is missing: %s\n' "${passfile}" >&2
  echo "Create a keystore outside the repository with:" >&2
  printf '  keytool -genkeypair -v -keystore %q -alias %q -keyalg RSA -keysize 4096 -validity 10000\n' \
    "${keystore}" "${alias}" >&2
  printf 'Then put its password in %q and rerun packaging.\n' "${passfile}" >&2
  exit 1
fi

keystore=$(realpath "${keystore}")
passfile=$(realpath "${passfile}")
inside_repo=0
for credential in "${keystore}" "${passfile}"; do
  case "${credential}" in
    "${root}"|"${root}"/*)
      printf 'Signing credentials must be outside the repository: %s\n' "${credential}" >&2
      inside_repo=1
      ;;
  esac
done
if [[ ${inside_repo} -ne 0 ]]; then
  exit 1
fi

host_build="${root}/build/host-tests"
echo "Running helper host tests..."
cmake -S "${root}/helper" -B "${host_build}" -DCMAKE_BUILD_TYPE=Release
host_tests=$(ctest --test-dir "${host_build}" -N)
if ! grep -q 'daemon_harness' <<<"${host_tests}"; then
  echo "The host suite did not register daemon_harness; refusing to package" >&2
  exit 1
fi
cmake --build "${host_build}" -j8
ctest --test-dir "${host_build}" --output-on-failure

echo "Running app unit tests..."
"${root}/gradlew" -p "${root}" testDebugUnitTest --rerun-tasks --console=plain

echo "Running uninstall tests..."
bash "${root}/scripts/test-uninstall.sh"

build_dir="${root}/build-android"
echo "Building sugartoolboxd for arm64-v8a..."
cmake -S "${root}/helper" -B "${build_dir}" \
  -DCMAKE_TOOLCHAIN_FILE="${NDK}/build/cmake/android.toolchain.cmake" \
  -DANDROID_ABI=arm64-v8a \
  -DANDROID_PLATFORM=android-26 \
  -DCMAKE_BUILD_TYPE=Release
cmake --build "${build_dir}" --target sugartoolboxd -j8

helper_bin="${build_dir}/sugartoolboxd"
if [[ ! -f "${helper_bin}" ]]; then
  printf 'Build produced no helper binary at %s\n' "${helper_bin}" >&2
  exit 1
fi

work_dir=$(mktemp -d)
chmod 700 "${work_dir}"
trap 'rm -rf "${work_dir}"' EXIT
stage="${work_dir}/module"
mkdir -p "${stage}"
module_files=(module.prop customize.sh service.sh uninstall.sh sepolicy.rule mouse-interface.jar fusion-host.jar display-focus.jar)
for file in "${module_files[@]}"; do
  if [[ ! -f "${root}/module/${file}" ]]; then
    printf 'Module payload is missing %s\n' "${root}/module/${file}" >&2
    exit 1
  fi
  cp "${root}/module/${file}" "${stage}/${file}"
done
cp "${helper_bin}" "${stage}/sugartoolboxd"
chmod 0755 "${stage}/sugartoolboxd" "${stage}/service.sh" "${stage}/uninstall.sh"

module_name="sugar-toolbox-helper-v${version}.zip"
module_zip="${out_dir}/${module_name}"
rm -f "${module_zip}"
(
  cd "${stage}"
  zip -q -X "${module_zip}" "${module_files[@]}" sugartoolboxd
)
module_listing=$(unzip -l "${module_zip}")
for required in module.prop sugartoolboxd fusion-host.jar display-focus.jar; do
  if ! grep -Eq "[[:space:]]${required}$" <<<"${module_listing}"; then
    printf 'Module zip has no root-level %s\n' "${required}" >&2
    exit 1
  fi
done

echo "Building unsigned release APK..."
"${root}/gradlew" -p "${root}" assembleRelease --console=plain
unsigned_apk="${root}/app/build/outputs/apk/release/app-release-unsigned.apk"
if [[ ! -f "${unsigned_apk}" ]]; then
  printf 'Build produced no unsigned APK at %s\n' "${unsigned_apk}" >&2
  exit 1
fi

aligned_apk="${work_dir}/app-release-aligned.apk"
"${zipalign}" -f -p 4 "${unsigned_apk}" "${aligned_apk}"

# apksigner shares one reader per file path, so passing the same single-line
# file to both --ks-pass and --key-pass hits EOF on the second read.
key_passfile="${work_dir}/key.pass"
install -m 0600 "${passfile}" "${key_passfile}"

apk_name="sugar1-toolbox-v${version}.apk"
out_apk="${out_dir}/${apk_name}"
"${apksigner}" sign \
  --ks "${keystore}" \
  --ks-pass "file:${passfile}" \
  --key-pass "file:${key_passfile}" \
  --ks-key-alias "${alias}" \
  --out "${out_apk}" \
  "${aligned_apk}"

cert_output=$("${apksigner}" verify --print-certs "${out_apk}")
printf '%s\n' "${cert_output}"
mapfile -t cert_digests < <(
  sed -n 's/^Signer #1 certificate SHA-256 digest: //p' <<<"${cert_output}" | tr 'A-F' 'a-f'
)
if [[ ${#cert_digests[@]} -ne 1 || ! "${cert_digests[0]}" =~ ^[0-9a-f]{64}$ ]]; then
  echo "Could not extract one SHA-256 certificate digest from apksigner" >&2
  exit 1
fi
apk_cert_sha256=${cert_digests[0]}

module_sha256=$(sha256sum "${module_zip}" | cut -d' ' -f1)
apk_sha256=$(sha256sum "${out_apk}" | cut -d' ' -f1)
(
  cd "${out_dir}"
  sha256sum "${module_name}" "${apk_name}" >SHA256SUMS
)

cat <<EOF

Created:
  ${module_zip}
  ${out_apk}
  ${out_dir}/SHA256SUMS

Add to release/release.lock:
toolbox_version=${module_version}
toolbox_helper_module_zip=${module_name}
toolbox_helper_module_sha256=${module_sha256}
toolbox_apk_zip=${apk_name}
toolbox_apk_sha256=${apk_sha256}
toolbox_apk_cert_sha256=${apk_cert_sha256}
EOF
