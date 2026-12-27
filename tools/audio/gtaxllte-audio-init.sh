#!/bin/sh
# Copyright (C) 2026 0xweird0
# https://github.com/0xweird0/sm-t585-linux

CARD=${CARD:-SMT585}
DRY=${DRY:-0}
failed=0

command -v amixer >/dev/null 2>&1 || { echo "amixer not found: install alsa-utils"; exit 1; }

i=0
while [ "$DRY" != 1 ] && ! amixer -c "$CARD" info >/dev/null 2>&1; do
	i=$((i + 1))
	[ "$i" -ge 30 ] && { echo "sound card $CARD not found: are the modules installed?"; exit 1; }
	sleep 1
done

run() {
	if [ "$DRY" = 1 ]; then
		echo "amixer -c $CARD $*"
	elif ! amixer -q -c "$CARD" "$@" >/dev/null 2>&1; then
		echo "failed: $*"
		failed=1
	fi
}
sw()  { run sset "$1" "$2"; }
raw() { run cset "name=$1" "$2"; }

sw 'SPK' on
sw 'HP' on
sw 'RCV' off

sw 'DAC L1 Mux' 'IF1 DAC1'
sw 'DAC R1 Mux' 'IF1 DAC1'
sw 'DAC L2 Mux' 'IF1 DAC2'
sw 'DAC R2 Mux' 'IF1 DAC2'

sw 'DAC L1 Source' 'DAC'
sw 'DAC R1 Source' 'DAC'
sw 'SPO' on
sw 'HPO L' on
sw 'HPO R' on
sw 'DAC1' on
sw 'DAC2' on

sw 'Stereo DAC MIXL DAC L1' on
sw 'Stereo DAC MIXR DAC R1' on
sw 'Stereo DAC MIXL DAC L2' off
sw 'Stereo DAC MIXR DAC R2' off
sw 'DAC L2 Source' 'Stereo DAC Mixer'
sw 'DAC R2 Source' 'Stereo DAC Mixer'
sw 'SPK MIXL DAC L2' on
sw 'SPK MIXR DAC R2' on
sw 'SPKVOL L' on
sw 'SPKVOL R' on
sw 'SPO L MIX DAC L2' off
sw 'SPO R MIX DAC R2' off
sw 'SPO L MIX SPKVOL L' on
sw 'SPO R MIX SPKVOL R' on

sw 'AP0 En' on
sw 'Mixer En' on
sw 'CH1 Mixer En' on
sw 'CH2 Mixer En' on
sw 'CH3 Mixer En' on
sw 'CH4 Mixer En' on

raw 'DOUT Mux1' 1
raw 'IN3 Boost Volume' 45
# +15 dB: speech was almost silent. The next 'Boost Gain' step distorts
raw 'STO1 ADC Capture Volume' 87
raw 'RECMIX1L BST3 Switch' on
raw 'RECMIX1R BST3 Switch' on
raw 'Stereo1 ADC1 Source' ADC
raw 'Stereo1 ADC MIXL ADC1 Switch' on
raw 'Stereo1 ADC MIXR ADC1 Switch' on

sw 'Speaker' 100%
sw 'Headphone' 25

[ "$failed" = 0 ] && echo "audio ready"
exit "$failed"
