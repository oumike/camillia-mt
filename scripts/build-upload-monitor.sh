#!/bin/bash

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$SCRIPT_DIR/.."

ENV_NAME="tdeck"
DEBUG_ENV_NAME="tdeck-debug"
TDECK_PRO_ENV_NAME="tdeck-pro"
CARDPUTER_ENV_NAME="cardputer-cap"
HELTEC_ENV_NAME="heltec-v4"
HELTEC_R8_ENV_NAME="heltec-r8"
TLORA_ENV_NAME="tlora-pager-tft"
ATTAKY_ENV_NAME="mesh-deck"
M9_ENV_NAME="m9"
WIO_TRACKER_L2_ENV_NAME="wio-tracker-l2"
CROWPANEL_35_ENV_NAME="crowpanel-35"
CROWPANEL_50_ENV_NAME="crowpanel-50"
P4_AMOLED_SX1262_ENV_NAME="p4-amoled-sx1262"
P4_AMOLED_LR2021_ENV_NAME="p4-amoled-lr2021"
TANMATSU_ENV_NAME="tanmatsu"
DEFAULT_PIO_CORE_DIR="${PLATFORMIO_CORE_DIR:-$HOME/.platformio}"
P4_PIO_CORE_DIR="${CAMILLIA_P4_PIO_CORE_DIR:-${DEFAULT_PIO_CORE_DIR}-p4}"
ENV_EXPLICIT=false
ERASE_FIRST=false
FULLCLEAN=false
JUST_BUILD=false
# The CardputerZero is a Linux app, not a PlatformIO env: built in Docker by
# linux/build.sh and installed over ssh as a .deb.
CARDPUTER_ZERO=false
CZ_HOST="${CAMILLIA_CZ_HOST:-mike@basil}"

has_env() {
	local env_name="$1"
	grep -q "^\[env:${env_name}\]" platformio.ini
}

# Every [env:NAME] in platformio.ini, in file order. Read from the file rather
# than from the list of device flags below so a newly added environment is
# covered by --just-build the day it lands, without touching this script.
# Except native, which is the host unit tests (`pio test -e native`), not a
# firmware build.
all_envs() {
	sed -n 's/^\[env:\(.*\)\]$/\1/p' platformio.ini | grep -vx native
}

# Human label for an env, for the --just-build summary. Falls back to the env
# name itself, which is what any environment not in the device menu gets.
env_label() {
	case "$1" in
		tdeck)                     echo "LilyGo T-Deck" ;;
		"$TDECK_PRO_ENV_NAME")     echo "LilyGo T-Deck Pro" ;;
		"$DEBUG_ENV_NAME")         echo "LilyGo T-Deck (debug)" ;;
		"$CARDPUTER_ENV_NAME")     echo "M5Stack Cardputer + Cap LoRa/GPS" ;;
		"$TLORA_ENV_NAME")         echo "LilyGo T-Lora Pager TFT" ;;
		"$HELTEC_ENV_NAME")        echo "Heltec V4 Expansion Kit" ;;
		"$HELTEC_R8_ENV_NAME")     echo "Heltec V4-R8 + Expansion Kit V2" ;;
		"$ATTAKY_ENV_NAME")        echo "Attaky Mesh Deck (LoRa Junior or Pager)" ;;
		"$M9_ENV_NAME")            echo "Elecrow ThinkNode M9" ;;
		"$WIO_TRACKER_L2_ENV_NAME") echo "Seeed Wio Tracker L2" ;;
		"$CROWPANEL_35_ENV_NAME") echo "Elecrow CrowPanel Advance 3.5" ;;
		"$CROWPANEL_50_ENV_NAME") echo "Elecrow CrowPanel Advance 5.0" ;;
		"$P4_AMOLED_SX1262_ENV_NAME") echo "LilyGo T-Display P4 AMOLED (SX1262)" ;;
		"$P4_AMOLED_LR2021_ENV_NAME") echo "LilyGo T-Display P4 AMOLED (LR2021)" ;;
		*)                         echo "$1" ;;
	esac
}

select_env_or_exit() {
	local env_name="$1"
	local not_found_msg="$2"
	local extra_msg="${3:-}"

	if has_env "$env_name"; then
		ENV_NAME="$env_name"
		ENV_EXPLICIT=true
		return
	fi

	echo "$not_found_msg"
	if [ -n "$extra_msg" ]; then
		echo "$extra_msg"
	fi
	exit 1
}

prompt_for_device() {
	local options=()
	local labels=()

	if has_env "tdeck"; then
		options+=("tdeck")
		labels+=("LilyGo T-Deck")
	fi
	if has_env "$TDECK_PRO_ENV_NAME"; then
		options+=("$TDECK_PRO_ENV_NAME")
		labels+=("LilyGo T-Deck Pro")
	fi
	if has_env "$CARDPUTER_ENV_NAME"; then
		options+=("$CARDPUTER_ENV_NAME")
		labels+=("M5Stack Cardputer + Cap LoRa/GPS")
	fi
	if has_env "$TLORA_ENV_NAME"; then
		options+=("$TLORA_ENV_NAME")
		labels+=("LilyGo T-Lora Pager TFT")
	fi
	if has_env "$HELTEC_ENV_NAME"; then
		options+=("$HELTEC_ENV_NAME")
		labels+=("Heltec V4 Expansion Kit")
	fi
	if has_env "$HELTEC_R8_ENV_NAME"; then
		options+=("$HELTEC_R8_ENV_NAME")
		labels+=("Heltec V4-R8 + Expansion Kit V2")
	fi
	if has_env "$ATTAKY_ENV_NAME"; then
		options+=("$ATTAKY_ENV_NAME")
		labels+=("Attaky Mesh Deck (LoRa Junior or Pager)")
	fi
	if has_env "$M9_ENV_NAME"; then
		options+=("$M9_ENV_NAME")
		labels+=("Elecrow ThinkNode M9")
	fi
	if has_env "$WIO_TRACKER_L2_ENV_NAME"; then
		options+=("$WIO_TRACKER_L2_ENV_NAME")
		labels+=("Seeed Wio Tracker L2")
	fi
	if has_env "$CROWPANEL_35_ENV_NAME"; then
		options+=("$CROWPANEL_35_ENV_NAME")
		labels+=("Elecrow CrowPanel Advance 3.5")
	fi
	if has_env "$CROWPANEL_50_ENV_NAME"; then
		options+=("$CROWPANEL_50_ENV_NAME")
		labels+=("Elecrow CrowPanel Advance 5.0")
	fi
	if has_env "$P4_AMOLED_SX1262_ENV_NAME"; then
		options+=("$P4_AMOLED_SX1262_ENV_NAME")
		labels+=("LilyGo T-Display P4 AMOLED (SX1262)")
	fi
	if has_env "$P4_AMOLED_LR2021_ENV_NAME"; then
		options+=("$P4_AMOLED_LR2021_ENV_NAME")
		labels+=("LilyGo T-Display P4 AMOLED (LR2021)")
	fi

	options+=("cardputer-zero")
	labels+=("M5Stack CardputerZero (Linux app, installs over ssh to $CZ_HOST)")

	if [ "${#options[@]}" -eq 0 ]; then
		echo "No supported device environments found in platformio.ini"
		exit 1
	fi

	if [ ! -t 0 ]; then
		ENV_NAME="${options[0]}"
		echo "[PIO] Non-interactive shell detected, using device env: $ENV_NAME"
		return
	fi

	echo "Select device to build for:"
	for i in "${!options[@]}"; do
		printf "  %d) %s (%s)\n" "$((i + 1))" "${labels[$i]}" "${options[$i]}"
	done

	while true; do
		read -r -p "Enter choice [1-${#options[@]}]: " choice
		if [[ "$choice" =~ ^[0-9]+$ ]] && [ "$choice" -ge 1 ] && [ "$choice" -le "${#options[@]}" ]; then
			ENV_NAME="${options[$((choice - 1))]}"
			[ "$ENV_NAME" = "cardputer-zero" ] && CARDPUTER_ZERO=true
			echo "[PIO] Selected device env: $ENV_NAME"
			return
		fi
		echo "Invalid selection. Please choose a number between 1 and ${#options[@]}."
	done
}

show_usage() {
	echo "Usage: $0 [--tdeck|-t] [--tdeck-pro|-p] [--debug|-d] [--cardputer|-C] [--pager|-P] [--heltec|-H] [--heltec-r8|-R] [--mesh-deck|-M] [--m9|-9] [--wio-tracker-l2] [--crowpanel-35] [--crowpanel-50] [--p4-amoled-sx1262|--p4-amoled-lr2021] [--tanmatsu] [--cardputer-zero|-Z [--cz-host=USER@HOST]] [--erase|-E] [--fullclean|-F] [--just-build|-B]"
	echo "  --tdeck, -t  Use T-Deck environment (tdeck)"
	echo "  --tdeck-pro, -p  Use T-Deck Pro environment ($TDECK_PRO_ENV_NAME)"
	echo "  --debug, -d   Use debug PlatformIO environment ($DEBUG_ENV_NAME)"
	echo "  --cardputer, -C  Use Cardputer + Cap LoRa/GPS environment ($CARDPUTER_ENV_NAME)"
	echo "  --pager, -P   Use T-Lora Pager TFT environment ($TLORA_ENV_NAME)"
	echo "  --heltec, -H  Use Heltec V4 expansion environment ($HELTEC_ENV_NAME), either orientation"
	echo "  --heltec-r8, -R  Use Heltec V4-R8 environment ($HELTEC_R8_ENV_NAME), either orientation"
	echo "  --mesh-deck, --attaky, -M  Use Attaky Mesh Deck environment ($ATTAKY_ENV_NAME); one build for the LoRa Junior, Pager and Pager 1W"
	echo "  --m9, -9      Use Elecrow ThinkNode M9 environment ($M9_ENV_NAME)"
	echo "  --wio-tracker-l2  Use Seeed Wio Tracker L2 environment ($WIO_TRACKER_L2_ENV_NAME)"
	echo "  --crowpanel-35  Use Elecrow CrowPanel Advance 3.5\" environment ($CROWPANEL_35_ENV_NAME)"
	echo "  --crowpanel-50  Use Elecrow CrowPanel Advance 5.0\" environment ($CROWPANEL_50_ENV_NAME)"
	echo "  --p4-amoled-sx1262  Use LilyGo T-Display P4 AMOLED SX1262 environment ($P4_AMOLED_SX1262_ENV_NAME)"
	echo "  --p4-amoled-lr2021  Use LilyGo T-Display P4 AMOLED LR2021 environment ($P4_AMOLED_LR2021_ENV_NAME)"
	echo "  --tanmatsu          Use Nicolai Electronics Tanmatsu environment ($TANMATSU_ENV_NAME)"
	echo "  --cardputer-zero, -Z  Build the CardputerZero app .deb (linux/build.sh, Docker)"
	echo "                and install it over ssh with apt. No monitor."
	echo "  --cz-host=USER@HOST  CardputerZero to install on (default \$CAMILLIA_CZ_HOST,"
	echo "                else mike@basil). Needs key auth and passwordless sudo."
	echo "                If neither is provided, you'll be prompted to choose a device."
	echo "  --erase, -E   Erase flash before clean build/upload"
	echo "                M9 uses the combined upload_erase target."
	echo "  --fullclean, -F  Run PlatformIO fullclean before upload"
	echo "  --just-build, -B  Compile only - no upload, no monitor, no device needed."
	echo "                Builds every environment in platformio.ini, or just the"
	echo "                one named by a device flag. Keeps going after a failure"
	echo "                and prints a pass/fail summary; exits non-zero if any"
	echo "                environment failed to build."
}

run_pio_for_env() {
	local env_name="$1"
	shift
	case "$env_name" in
		p4-amoled-*|tanmatsu) PLATFORMIO_CORE_DIR="$P4_PIO_CORE_DIR" pio "$@" ;;
		*)           pio "$@" ;;
	esac
}

run_pio_target() {
	local target="$1"
	local label="$2"
	echo "[PIO] $label ($ENV_NAME)..."
	run_pio_for_env "$ENV_NAME" run -e "$ENV_NAME" -t "$target"
}

# The Tanmatsu enumerates two USB serial ports: the ESP32-P4 and its ESP32-C6
# radio coprocessor. PlatformIO's auto-detect can pick the C6. That's harmless,
# because esptool aborts on the chip mismatch before writing anything. So try
# each port in turn and keep the first one that works for later steps.
DEVICE_PORT=""

serial_port_candidates() {
	local p
	for p in /dev/cu.usbmodem* /dev/ttyACM*; do
		[ -e "$p" ] && echo "$p"
	done
}

needs_port_fallback() {
	[ "$ENV_NAME" = "$TANMATSU_ENV_NAME" ]
}

run_pio_flash_target() {
	local target="$1"
	local label="$2"

	if ! needs_port_fallback; then
		run_pio_target "$target" "$label"
		return
	fi

	local ports=()
	if [ -n "$DEVICE_PORT" ]; then
		ports=("$DEVICE_PORT")
	else
		local p
		while IFS= read -r p; do
			ports+=("$p")
		done < <(serial_port_candidates)
	fi

	if [ "${#ports[@]}" -eq 0 ]; then
		echo "[PIO] No USB serial ports found for $ENV_NAME. Is the device connected?"
		return 1
	fi

	local port
	for port in "${ports[@]}"; do
		echo "[PIO] $label ($ENV_NAME) on $port..."
		if run_pio_for_env "$ENV_NAME" run -e "$ENV_NAME" -t "$target" --upload-port "$port"; then
			DEVICE_PORT="$port"
			return 0
		fi
		echo "[PIO] $label failed on $port."
	done

	echo "[PIO] $label failed on every port: ${ports[*]}"
	return 1
}

format_duration() {
	local total_seconds="$1"
	local hours=$((total_seconds / 3600))
	local minutes=$(((total_seconds % 3600) / 60))
	local seconds=$((total_seconds % 60))

	if [ "$hours" -gt 0 ]; then
		printf "%dh %02dm %02ds" "$hours" "$minutes" "$seconds"
	else
		printf "%dm %02ds" "$minutes" "$seconds"
	fi
}

# CardputerZero: build the .deb in Docker, then install it on the device.
# With --just-build, build only. The subshell keeps cleanup traps local.
run_cardputer_zero() (
	local started_docker=false
	stop_cz_docker() {
		[ "$started_docker" = true ] || return 0
		started_docker=false
		local containers
		if ! containers="$(docker ps -q)"; then
			echo "[CZ] Could not check running containers; leaving Docker open." >&2
			return 1
		fi
		if [ -n "$containers" ]; then
			echo "[CZ] Other containers are running; leaving Docker open."
			return 0
		fi
		echo "[CZ] Closing Docker..."
		if ! osascript -e 'tell application "Docker" to quit'; then
			echo "[CZ] Could not close Docker." >&2
			return 1
		fi
	}
	trap 'status=$?; trap - EXIT; stop_cz_docker || status=1; exit "$status"' EXIT
	trap 'exit 130' INT
	trap 'exit 143' TERM
	if ! docker info >/dev/null 2>&1; then
		if [ "$(uname)" = "Darwin" ]; then
			local docker_running
			if ! docker_running="$(osascript -e 'application "Docker" is running')"; then
				echo "[CZ] Could not determine whether Docker is already open." >&2
				exit 1
			fi
			if [ "$docker_running" = "false" ]; then
				echo "[CZ] Starting Docker..."
				open -a Docker
				started_docker=true
			else
				echo "[CZ] Waiting for Docker..."
			fi
			local i
			for i in $(seq 1 60); do
				docker info >/dev/null 2>&1 && break
				sleep 2
			done
		fi
		if ! docker info >/dev/null 2>&1; then
			echo "[CZ] Docker is not running; linux/build.sh needs it."
			exit 1
		fi
	fi

	local start_ts end_ts
	start_ts="$(date +%s)"
	if [ "$JUST_BUILD" = true ]; then
		echo "[CZ] Build (CardputerZero app)..."
		linux/build.sh
		stop_cz_docker
		end_ts="$(date +%s)"
		echo "[CZ] Build completed in $(format_duration $((end_ts - start_ts)))."
		return
	fi

	echo "[CZ] Build and package (CardputerZero .deb)..."
	linux/build.sh --deb
	stop_cz_docker
	local deb
	deb="$(ls -t linux/build/camillia-cardputer-zero-*_arm64.deb 2>/dev/null | head -1)"
	if [ -z "$deb" ]; then
		echo "[CZ] No .deb produced in linux/build/."
		exit 1
	fi
	local remote="/tmp/$(basename "$deb")"
	echo "[CZ] Installing $(basename "$deb") on $CZ_HOST..."
	# On a terminal, show scp's transfer bar and apt's install bar (which needs
	# a tty on the far end, hence ssh -t). Piped or in CI, stay quiet.
	if [ -t 1 ]; then
		scp "$deb" "$CZ_HOST:$remote"
		ssh -t "$CZ_HOST" "sudo apt-get install -y --reinstall -o Dpkg::Progress-Fancy=1 '$remote' && rm -f '$remote'"
	else
		scp -q "$deb" "$CZ_HOST:$remote"
		ssh "$CZ_HOST" "sudo apt-get install -y --reinstall '$remote' >/dev/null && rm -f '$remote'"
	fi
	end_ts="$(date +%s)"
	echo "[CZ] Installed on $CZ_HOST in $(format_duration $((end_ts - start_ts)))."
)

for arg in "$@"; do
	case "$arg" in
		--tdeck|-t)
			select_env_or_exit "tdeck" "Environment 'tdeck' not found in platformio.ini"
			;;
		--tdeck-pro|-p)
			select_env_or_exit "$TDECK_PRO_ENV_NAME" "Environment '$TDECK_PRO_ENV_NAME' not found in platformio.ini"
			;;
		--debug|-d)
			select_env_or_exit "$DEBUG_ENV_NAME" "Debug environment '$DEBUG_ENV_NAME' not found in platformio.ini" "Tip: add [env:$DEBUG_ENV_NAME] or run without --debug."
			;;
		--erase|-E)
			ERASE_FIRST=true
			;;
		--fullclean|-F)
			FULLCLEAN=true
			;;
		--just-build|-B)
			JUST_BUILD=true
			;;
		--cardputer|-C)
			select_env_or_exit "$CARDPUTER_ENV_NAME" "Environment '$CARDPUTER_ENV_NAME' not found in platformio.ini"
			;;
		--pager|-P)
			select_env_or_exit "$TLORA_ENV_NAME" "Environment '$TLORA_ENV_NAME' not found in platformio.ini"
			;;
		--heltec|-H)
			select_env_or_exit "$HELTEC_ENV_NAME" "Environment '$HELTEC_ENV_NAME' not found in platformio.ini"
			;;
		--heltec-r8|-R)
			select_env_or_exit "$HELTEC_R8_ENV_NAME" "Environment '$HELTEC_R8_ENV_NAME' not found in platformio.ini"
			;;
		--mesh-deck|--attaky|-M)
			select_env_or_exit "$ATTAKY_ENV_NAME" "Environment '$ATTAKY_ENV_NAME' not found in platformio.ini"
			;;
		--m9|-9)
			select_env_or_exit "$M9_ENV_NAME" "Environment '$M9_ENV_NAME' not found in platformio.ini"
			;;
		--wio-tracker-l2)
			select_env_or_exit "$WIO_TRACKER_L2_ENV_NAME" "Environment '$WIO_TRACKER_L2_ENV_NAME' not found in platformio.ini"
			;;
		--crowpanel-35)
			select_env_or_exit "$CROWPANEL_35_ENV_NAME" "Environment '$CROWPANEL_35_ENV_NAME' not found in platformio.ini"
			;;
		--crowpanel-50)
			select_env_or_exit "$CROWPANEL_50_ENV_NAME" "Environment '$CROWPANEL_50_ENV_NAME' not found in platformio.ini"
			;;
		--p4-amoled-sx1262)
			select_env_or_exit "$P4_AMOLED_SX1262_ENV_NAME" "Environment '$P4_AMOLED_SX1262_ENV_NAME' not found in platformio.ini"
			;;
		--p4-amoled-lr2021)
			select_env_or_exit "$P4_AMOLED_LR2021_ENV_NAME" "Environment '$P4_AMOLED_LR2021_ENV_NAME' not found in platformio.ini"
			;;
		--tanmatsu)
			select_env_or_exit "$TANMATSU_ENV_NAME" "Environment '$TANMATSU_ENV_NAME' not found in platformio.ini"
			;;
		--cardputer-zero|-Z)
			CARDPUTER_ZERO=true
			ENV_EXPLICIT=true
			;;
		--cz-host=*)
			CZ_HOST="${arg#--cz-host=}"
			;;
		--help|-h)
			show_usage
			exit 0
			;;
		*)
			echo "Unknown argument: $arg"
			show_usage
			exit 1
			;;
	esac
done

if [ "$CARDPUTER_ZERO" = true ]; then
	if [ "$ERASE_FIRST" = true ] || [ "$FULLCLEAN" = true ]; then
		echo "--erase and --fullclean are PlatformIO options; they do not apply to --cardputer-zero."
		exit 1
	fi
	run_cardputer_zero
	exit 0
fi

if ! command -v pio >/dev/null 2>&1; then
	echo "PlatformIO CLI not found: install it or run from an environment that provides 'pio'."
	exit 1
fi

if [ "$JUST_BUILD" = true ]; then
	if [ "$ERASE_FIRST" = true ]; then
		echo "--erase needs a connected device; it cannot be combined with --just-build."
		exit 1
	fi

	# A device flag narrows the sweep to that one environment: "--just-build -t"
	# is the natural way to compile-check the board you are working on without
	# a cable. With no device flag, every environment gets built.
	BUILD_ENVS=()
	if [ "$ENV_EXPLICIT" = true ]; then
		BUILD_ENVS+=("$ENV_NAME")
	else
		while IFS= read -r env; do
			[ -n "$env" ] && BUILD_ENVS+=("$env")
		done < <(all_envs)
	fi

	if [ "${#BUILD_ENVS[@]}" -eq 0 ]; then
		echo "No environments found in platformio.ini"
		exit 1
	fi

	echo "[PIO] Build-only sweep over ${#BUILD_ENVS[@]} environment(s)."
	SWEEP_START_TS="$(date +%s)"
	RESULTS=()
	FAILED=0

	for env in "${BUILD_ENVS[@]}"; do
		echo
		echo "===================================================================="
		echo "[PIO] Building $env ($(env_label "$env"))"
		echo "===================================================================="

		ENV_START_TS="$(date +%s)"
		if [ "$FULLCLEAN" = true ]; then
			echo "[PIO] Full clean ($env)..."
			# A clean failure is the env's failure: building on top of a
			# half-cleaned tree would report a result about the wrong sources.
			if ! run_pio_for_env "$env" run -e "$env" -t fullclean; then
				ENV_END_TS="$(date +%s)"
				RESULTS+=("FAIL  $env  (fullclean)  $(format_duration $((ENV_END_TS - ENV_START_TS)))")
				FAILED=$((FAILED + 1))
				continue
			fi
		fi

		# No -t: the default target is a plain build. Failures are collected
		# rather than aborting the sweep — the point of building everything is
		# to find out which ones are broken, not just the first.
		if run_pio_for_env "$env" run -e "$env"; then
			ENV_END_TS="$(date +%s)"
			SIZE_NOTE=""
			ENV_BIN=".pio/build/${env}/firmware.bin"
			if [ -f "$ENV_BIN" ]; then
				SIZE_NOTE="  $(( $(wc -c <"$ENV_BIN") / 1024 )) KB"
			fi
			RESULTS+=("ok    $env  $(format_duration $((ENV_END_TS - ENV_START_TS)))${SIZE_NOTE}")
		else
			ENV_END_TS="$(date +%s)"
			RESULTS+=("FAIL  $env  $(format_duration $((ENV_END_TS - ENV_START_TS)))")
			FAILED=$((FAILED + 1))
		fi
	done

	SWEEP_END_TS="$(date +%s)"
	echo
	echo "===================================================================="
	echo "[PIO] Build summary"
	echo "===================================================================="
	for line in "${RESULTS[@]}"; do
		echo "  $line"
	done
	echo
	echo "[PIO] ${#BUILD_ENVS[@]} environment(s), $FAILED failed, total $(format_duration $((SWEEP_END_TS - SWEEP_START_TS)))."

	if [ "$FAILED" -gt 0 ]; then
		exit 1
	fi
	exit 0
fi

if [ "$ENV_EXPLICIT" = false ]; then
	prompt_for_device
	if [ "$CARDPUTER_ZERO" = true ]; then
		run_cardputer_zero
		exit 0
	fi
fi

UPLOAD_TARGET="upload"
UPLOAD_LABEL="Upload"
if [ "$ERASE_FIRST" = true ]; then
	if [ "$ENV_NAME" = "$M9_ENV_NAME" ]; then
		UPLOAD_TARGET="upload_erase"
		UPLOAD_LABEL="Erase flash and upload"
	else
		run_pio_flash_target "erase" "Erasing device flash"
	fi
fi

BUILD_START_TS="$(date +%s)"
if [ "$FULLCLEAN" = true ]; then
	run_pio_target "fullclean" "Full clean"
fi
if needs_port_fallback; then
	# Build once up front so a compile error fails once, not once per port.
	echo "[PIO] Build ($ENV_NAME)..."
	run_pio_for_env "$ENV_NAME" run -e "$ENV_NAME"
fi
run_pio_flash_target "$UPLOAD_TARGET" "$UPLOAD_LABEL"
BUILD_END_TS="$(date +%s)"
BUILD_ELAPSED_SECS=$((BUILD_END_TS - BUILD_START_TS))
echo "[PIO] Build completed in $(format_duration "$BUILD_ELAPSED_SECS")."

ELF_PATH=".pio/build/${ENV_NAME}/firmware.elf"
BIN_PATH=".pio/build/${ENV_NAME}/firmware.bin"
if [ -f "$ELF_PATH" ]; then
	ELF_SHA="$(shasum -a 256 "$ELF_PATH" | awk '{print $1}')"
	echo "[PIO] ELF SHA256: $ELF_SHA"
	echo "[PIO] Runtime monitor should show: ELF file SHA256: ${ELF_SHA:0:16}"
fi
if [ -f "$BIN_PATH" ]; then
	BIN_SHA="$(shasum -a 256 "$BIN_PATH" | awk '{print $1}')"
	echo "[PIO] BIN SHA256: $BIN_SHA"
fi

if [ -n "$DEVICE_PORT" ]; then
	echo "[PIO] Monitor ($ENV_NAME) on $DEVICE_PORT..."
	run_pio_for_env "$ENV_NAME" run -e "$ENV_NAME" -t monitor --monitor-port "$DEVICE_PORT"
else
	run_pio_target "monitor" "Monitor"
fi
