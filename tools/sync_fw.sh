#!/bin/bash
# Copy the publishable firmware sources from the private working tree (single source of truth) into fw/
# and rewrite the private paths. Nothing here is committed automatically.
#   usage: tools/sync_fw.sh [SRC]     (default: ~/Projekte/mein_synth_re/patches/055_lfo)
set -e
cd "$(dirname "$0")/.."
SRC=${1:-$HOME/Projekte/mein_synth_re/patches/055_lfo}
[ -f "$SRC/build.sh" ] || { echo "no build.sh in $SRC"; exit 1; }
# private only: user recordings, measurement scripts, bootloader marker test, granular tests/fuzzer
EXCL='^(_.*\.py|.*WIP.*|check_018\.py|test_data|screens|analyse_.*\.py|marker\.c|emu_granular\.py|emu_grpage\.py|emu_ds\.py|klick_.*\.py|.*\.log|ext_load_test|anim_page|.*\.o|.*\.elf|.*\.bin|.*\.ppf|.*\.dSYM|.*_test|fuzz_test|host_test|sd_test|__pycache__|README\.md)$'
mkdir -p fw
for f in $(ls "$SRC"); do
  echo "$f" | grep -Eq "$EXCL" && continue
  [ -f "$SRC/$f" ] || continue
  cp "$SRC/$f" "fw/$f"
done
# 052+: envyu DS (drum synth) lives in its own private folder → copied flat into fw/ (MIT, derived from Plaits, see NOTICE_DS.md)
DS="$SRC/../050_drumsynth"
if grep -q 050_drumsynth "$SRC/build.sh"; then
  for f in ds.c ds.h ds_play.c ds_play.h ds_edit.c ds_edit.h; do cp "$DS/$f" "fw/$f"; done
  cp "$DS/NOTICE.md" fw/NOTICE_DS.md
fi
# 053+: norns mod "play" (Lua) + installer; midigrid_weg = private notes
if [ -d "$SRC/norns" ]; then
  rm -rf fw/norns && mkdir -p fw/norns
  for f in "$SRC"/norns/*; do
    case "$(basename "$f")" in midigrid_weg) continue;; esac
    cp -R "$f" fw/norns/
  done
fi
# private paths → repo paths
for f in fw/*.sh fw/*.py fw/*.c fw/*.h; do
  sed -i.bak \
    -e 's#\$R/work/scripts/#$R/tools/#g' \
    -e 's#\$R/work/firmware\.bin#$R/stock/firmware.bin#g' \
    -e 's#\$R/firmware/mein_synth\.ppf_/mein_synth\.ppf#$R/stock/PolyendPlay_v1.6.0.ppf#g' \
    -e 's#\.\./\.\./work/firmware\.bin#../stock/firmware.bin#g' \
    -e 's#\.\./\.\./work/testbeat_120bpm\.wav#../stock/testbeat_120bpm.wav#g' \
    -e 's#R=\.\./\.\.$#R=..#' \
    -e 's#PolyendPlay_v1\.6\.0_slicer\.ppf#PolyendPlay_v1.6.0_mod.ppf#g' \
    -e 's#\.\./012_usb_audio/desc\.bin#fixtures/desc_stereo.bin#g' \
    -e 's#\.\./012_usb_audio/check_desc\.py#fixtures/check_desc_stereo.py#g' \
    -e 's#os\.path\.join(HERE, "\.\.", "\.\.", "firmware", "mein_synth\.ppf_", "mein_synth\.ppf")#os.path.join(HERE, "..", "stock", "PolyendPlay_v1.6.0.ppf")#g' \
    -e 's#R=\$(cd \.\./\.\. \&\& pwd)#R=$(cd .. \&\& pwd)#g' \
    -e 's#-w /w/patches/\$(basename "\$PWD")#-w /w/fw#g' \
    -e 's#"\.\./050_drumsynth/#"#g' \
    -e 's#^DSD=\.\./050_drumsynth#DSD=.#' \
    "$f" && rm -f "$f.bak"
done
cp "$SRC/../../work/scripts/patch_ppf.py" "$SRC/../../work/scripts/thumb_bl.py" tools/   # Build-Werkzeuge (Segmentwechsel > 64 KB)
mkdir -p tools/docker32 && cp "$SRC/../../work/docker32/Dockerfile" tools/docker32/ 2>/dev/null || true
sed -i.bak -e 's#work/docker32#tools/docker32#g' -e 's#work/uc/bin/pip#pip#g' fw/test32.sh fw/test_all.sh fw/test_all_mac.sh && rm -f fw/*.bak
rm -f fw/modinit.c fw/lr_test.c        # replaced by sl_init / wv_test in the new sources
echo "synced from $SRC"; grep -l "work/\|mein_synth" fw/* 2>/dev/null | sed 's/^/WARNING private path left in: /' || true
