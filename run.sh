#!/usr/bin/env bash
set -euo pipefail

root="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
build_dir="${NICE_MIXER_BUILD_DIR:-$root/build}"
config_dir="${XDG_CONFIG_HOME:-$HOME/.config}/nice-mixer"
config="$config_dir/mixer.json"
custom_config=false
mode=run
run_tests=true

usage() {
    cat <<'HELP'
Usage: ./run.sh [--test-only | --build-only | --skip-tests] [--config FILE]
       ./run.sh --init-config
       ./run.sh --help

By default: configure, build, run the automated tests, and launch Nice Mixer.
--test-only    Build and run tests without launching the application.
--build-only   Build without running tests or launching.
--skip-tests   Build and launch without running tests.
--config FILE  Launch with the specified existing JSON configuration.
--init-config  Create the example user configuration if missing, then exit.
--help         Show this help.

Set NICE_MIXER_BUILD_DIR to use a different build directory.
HELP
}

set_mode() {
    if [[ "$mode" != run || "$run_tests" == false ]]; then
        echo "Choose only one of --test-only, --build-only, --skip-tests or --init-config." >&2
        exit 2
    fi
    mode="$1"
}

while (($#)); do
    case "$1" in
        --test-only) set_mode test ;;
        --build-only) set_mode build ;;
        --skip-tests) set_mode run; run_tests=false ;;
        --init-config) set_mode init ;;
        --config)
            if (($# < 2)) || [[ -z "$2" || "$2" == --* ]]; then
                echo "--config requires a JSON file path." >&2
                exit 2
            fi
            config="$2"
            custom_config=true
            shift
            ;;
        -h|--help) usage; exit 0 ;;
        *) echo "Unknown option: $1" >&2; usage >&2; exit 2 ;;
    esac
    shift
done

if [[ "$custom_config" == true && "$mode" != run ]]; then
    echo "--config is only used when launching Nice Mixer." >&2
    exit 2
fi

init_config() {
    if [[ ! -e "$config" && ! -L "$config" ]]; then
        mkdir -p -- "$config_dir"
        # Refuse to overwrite an existing configuration, even on a concurrent run.
        (set -o noclobber; cat "$root/config/mixer.example.json" > "$config")
        printf 'Created example configuration: %s\n' "$config"
        echo "Edit the channel names to match your PipeWire nodes (wpctl status -n)."
    fi
    if [[ ! -f "$config" || ! -r "$config" ]]; then
        printf 'Cannot read configuration: %s\n' "$config" >&2
        exit 1
    fi
}

if [[ "$mode" == init ]]; then
    init_config
    printf 'Configuration: %s\n' "$config"
    exit 0
fi

if [[ "$custom_config" == true && ( ! -f "$config" || ! -r "$config" ) ]]; then
    printf 'Cannot read configuration: %s\n' "$config" >&2
    exit 1
fi

echo "==> Configuring"
cmake -S "$root" -B "$build_dir" -DBUILD_TESTING=ON
echo "==> Building"
cmake --build "$build_dir" --parallel "${CMAKE_BUILD_PARALLEL_LEVEL:-$(nproc)}"

if [[ "$mode" == build ]]; then
    exit 0
fi

if [[ "$run_tests" == true ]]; then
    echo "==> Running automated tests (no live audio writes)"
    # Do not accidentally enable the optional read-only live device test.
    env -u NICE_MIXER_TEST_NODE -u NICE_MIXER_ISOLATED_TEST \
        ctest --test-dir "$build_dir" --output-on-failure --timeout 90 --no-tests=error
fi

if [[ "$mode" == test ]]; then
    exit 0
fi

if [[ "$custom_config" == false ]]; then
    init_config
fi
printf '==> Launching Nice Mixer with %s\n' "$config"
exec "$build_dir/nice-mixer" "$config"
