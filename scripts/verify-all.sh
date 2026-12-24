#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Reproducible end-to-end verification for OpenStage.
# Runs every stage in order and prints a per-stage summary even when a stage
# fails. Uses paths relative to the repository root and re-enters `nix develop`
# when the required toolchain is not already available.

set -uo pipefail

SCRIPT_PATH="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)/$(basename -- "${BASH_SOURCE[0]}")"
ROOT_DIR="$(cd -- "$(dirname -- "$SCRIPT_PATH")/.." && pwd)"
cd "$ROOT_DIR"

IN_NIX_SHELL=0
if [[ "${1:-}" == "--in-nix" ]]; then
    IN_NIX_SHELL=1
    shift
fi

case "${1:-}" in
    -h|--help)
        cat <<'EOF'
Uso: scripts/verify-all.sh

Executa, em sequência:
  1. Clang + ASan/UBSan: configure, build, ctest e lv2lint -E warn
  2. GCC: configure, build e ctest
  3. ./gradlew :shared:linuxX64Test
  4. ./gradlew :shared:allTests
  5. ./gradlew :android:testDebugUnitTest
  6. ./gradlew :android:assembleDebug

Fora do shell Nix, o script reexecuta automaticamente via `nix develop`
quando `nix` está disponível. Também pode ser chamado como:
  nix develop --command scripts/verify-all.sh

O código de saída é 0 somente se todas as etapas passarem.
EOF
        exit 0
        ;;
esac

if (($# > 0)); then
    echo "verify-all: argumento desconhecido: $1" >&2
    echo "Use --help para ver as opções." >&2
    exit 2
fi

required_tools=(cmake ninja pkg-config clang clang++ gcc g++ lv2lint java)
missing=()
for tool in "${required_tools[@]}"; do
    if ! command -v "$tool" >/dev/null 2>&1; then
        missing+=("$tool")
    fi
done
if [[ ! -x "$ROOT_DIR/gradlew" ]]; then
    missing+=("./gradlew")
fi

if ((${#missing[@]} > 0)); then
    if ((IN_NIX_SHELL == 0)) && command -v nix >/dev/null 2>&1; then
        echo "verify-all: ferramentas ausentes (${missing[*]}); reexecutando via nix develop..." >&2
        exec nix develop "$ROOT_DIR" --command bash "$SCRIPT_PATH" --in-nix
    fi
    cat >&2 <<EOF
verify-all: ambiente incompleto; ferramentas ausentes: ${missing[*]}
Entre no ambiente reprodutível com:
  nix develop
e execute novamente:
  scripts/verify-all.sh
EOF
    exit 2
fi

require_android_sdk() {
    if [[ -n "${ANDROID_HOME:-}" || -n "${ANDROID_SDK_ROOT:-}" || -f "$ROOT_DIR/local.properties" ]]; then
        return 0
    fi
    cat >&2 <<'EOF'
verify-all: Android SDK não configurado.
Use `nix develop` em x86_64-linux (o shell exporta ANDROID_HOME/ANDROID_SDK_ROOT)
ou configure ANDROID_HOME/ANDROID_SDK_ROOT/local.properties.
EOF
    return 1
}

run_lv2lint() {
    local bundle="$ROOT_DIR/build-clang/lv2/openstage.lv2"
    local lv2_spec_dir=""
    local lv2_path=""
    lv2_spec_dir="$(pkg-config --variable=lv2dir lv2 2>/dev/null || true)"
    lv2_path="${lv2_spec_dir:-${LV2_PATH:-}}"

    # The Clang build is instrumented with ASan/UBSan but lv2lint is a host
    # executable. Preload the matching sanitizer runtime, as the CTest entry
    # `openstage.lv2lint` does, so the instrumented LV2 module can be loaded.
    local arch=""
    case "$(uname -m)" in
        x86_64|amd64) arch="x86_64" ;;
        aarch64|arm64) arch="aarch64" ;;
    esac
    local candidates=()
    if [[ -n "$arch" ]]; then
        candidates+=("libclang_rt.asan-${arch}.so" "libclang_rt.asan-${arch}-linux.so")
    fi
    candidates+=("libasan.so")

    local preload=""
    local candidate resolved
    for candidate in "${candidates[@]}"; do
        resolved="$(clang -print-file-name="$candidate" 2>/dev/null || true)"
        if [[ -n "$resolved" && "$resolved" = /* && -e "$resolved" ]]; then
            preload="$resolved"
            break
        fi
    done

    local env_args=()
    if [[ -n "$lv2_path" ]]; then
        env_args+=("LV2_PATH=$lv2_path")
    fi
    if [[ -n "$preload" ]]; then
        env_args+=("LD_PRELOAD=${preload}${LD_PRELOAD:+:$LD_PRELOAD}")
        env_args+=("ASAN_OPTIONS=${ASAN_OPTIONS:+$ASAN_OPTIONS:}detect_leaks=0")
    fi

    if ((${#env_args[@]} > 0)); then
        env "${env_args[@]}" lv2lint \
            -I "$bundle" \
            -E warn \
            https://openstage.audio/plugins/openstage
    else
        lv2lint \
            -I "$bundle" \
            -E warn \
            https://openstage.audio/plugins/openstage
    fi
}

stage_clang() {
    cmake -S "$ROOT_DIR" -B "$ROOT_DIR/build-clang" -G Ninja \
        -DCMAKE_C_COMPILER=clang \
        -DCMAKE_CXX_COMPILER=clang++ \
        -DOPENSTAGE_ENABLE_SANITIZERS=ON || return 1
    cmake --build "$ROOT_DIR/build-clang" || return 1
    ctest --test-dir "$ROOT_DIR/build-clang" --output-on-failure || return 1
    run_lv2lint || return 1
}

stage_gcc() {
    cmake -S "$ROOT_DIR" -B "$ROOT_DIR/build-gcc" -G Ninja \
        -DCMAKE_C_COMPILER=gcc \
        -DCMAKE_CXX_COMPILER=g++ \
        -DOPENSTAGE_ENABLE_SANITIZERS=OFF || return 1
    cmake --build "$ROOT_DIR/build-gcc" || return 1
    ctest --test-dir "$ROOT_DIR/build-gcc" --output-on-failure || return 1
}

gradle_shared_linux_test() {
    ./gradlew --console=plain :shared:linuxX64Test
}

gradle_shared_all_tests() {
    ./gradlew --console=plain :shared:allTests
}

gradle_android_unit_tests() {
    require_android_sdk || return 1
    ./gradlew --console=plain :android:testDebugUnitTest
}

gradle_android_assemble_debug() {
    require_android_sdk || return 1
    ./gradlew --console=plain :android:assembleDebug
}

STAGE_NAMES=()
STAGE_STATUS=()
STAGE_SECONDS=()
FAILED=0

run_stage() {
    local name="$1"
    shift
    echo
    echo "======================================================================"
    echo "==> Etapa: $name"
    echo "======================================================================"
    local start=$SECONDS
    local rc=0
    "$@" || rc=$?
    local elapsed=$((SECONDS - start))
    STAGE_NAMES+=("$name")
    STAGE_SECONDS+=("$elapsed")
    if ((rc == 0)); then
        STAGE_STATUS+=("PASS")
        echo "--- $name: PASS (${elapsed}s)"
    else
        STAGE_STATUS+=("FAIL")
        FAILED=$((FAILED + 1))
        echo "--- $name: FAIL (rc=$rc, ${elapsed}s)" >&2
    fi
}

run_stage "clang-asan-ubsan+lv2lint" stage_clang
run_stage "gcc" stage_gcc
run_stage ":shared:linuxX64Test" gradle_shared_linux_test
run_stage ":shared:allTests" gradle_shared_all_tests
run_stage ":android:testDebugUnitTest" gradle_android_unit_tests
run_stage ":android:assembleDebug" gradle_android_assemble_debug

echo
echo "==================== RESUMO verify-all.sh ===================="
for i in "${!STAGE_NAMES[@]}"; do
    printf '%-30s %-4s %ss\n' \
        "${STAGE_NAMES[$i]}" "${STAGE_STATUS[$i]}" "${STAGE_SECONDS[$i]}"
done
echo "=============================================================="
if ((FAILED > 0)); then
    echo "RESULTADO: FALHOU ($FAILED de ${#STAGE_NAMES[@]} etapas)" >&2
    exit 1
fi
echo "RESULTADO: OK (${#STAGE_NAMES[@]}/${#STAGE_NAMES[@]} etapas)"
exit 0
