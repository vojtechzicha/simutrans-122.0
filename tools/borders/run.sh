#!/bin/bash
# Towns and villages by the real borders (documentation/fork-features/villages.md "Real borders").
#
#   tools/borders/run.sh SAVE.sve WORK          plan and dry run: WORK/out/plan.tsv, plan-summary.txt, dry-report.tsv
#   tools/borders/run.sh SAVE.sve WORK apply    also writes WORK/save/borders.sve and checks it against the plan
#
# Works on a copy in WORK (the save is never written). Needs the build (build/default/sim), uv, the pakset (PAKSET,
# default OneDrive's Games/Simutrans/pak128.cs), ../administrative-maps/build/raw (npm run fetch there) and
# ../simutrans-map/tools/corridor/anchors.json next to this repo. macOS (headless SDL); the batch steps are the same
# on Windows with sim.exe.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
HERE=$ROOT/tools/borders
SAVE=$1
WORK=$2
MODE=${3:-dry}
PAKSET=${PAKSET:-$HOME/OneDrive/Games/Simutrans/pak128.cs}
ANCHORS=${ANCHORS:-$ROOT/../simutrans-map/tools/corridor/anchors.json}

mkdir -p "$WORK/save" "$WORK/out"
WORK=$(cd "$WORK" && pwd)
[ -e "$WORK/pak128.cs" ] || ln -s "$PAKSET" "$WORK/pak128.cs"
for d in config text font themes; do
	rm -rf "${WORK:?}/$d"
	cp -r "$ROOT/simutrans/$d" "$WORK/"
done
cp "$ROOT/tests/simuconf.tab" "$WORK/simuconf.tab"
rm -f "$WORK/sim"
cp "$ROOT/build/default/sim" "$WORK/sim"
cp "$SAVE" "$WORK/save/game.sve"
sim() {
	(cd "$WORK" && SDL_VIDEODRIVER=dummy ./sim -use_workdir -singleuser -objects pak128.cs/ -nosound -nomidi "$@")
}

echo "1/6 houses and villages of the save"
echo "buildingdump buildings.tsv" > "$WORK/dump.txt"
sim -load game -forktest dump.txt > "$WORK/dump.out" 2>&1
sim -load game -export game.json > "$WORK/export.out" 2>&1

echo "2/6 RÚIAN layers and anchors"
[ -f "$WORK/ruian/ku.geojson" ] || python3 "$HERE/fetch.py" "$WORK/ruian"
cp "$ANCHORS" "$WORK/ruian/anchors.json"

echo "3/6 houses in the real borders"
uv run -q "$HERE/analyze.py" "$WORK" "$WORK/out"

echo "4/6 plan"
uv run -q "$HERE/plan.py" "$WORK/out"
cp "$WORK/out/plan.tsv" "$WORK/plan.tsv"

echo "5/6 dry run"
sim -load game -borders plan.tsv -borders-report dry-report.tsv > "$WORK/dry.out" 2>&1
grep -c . "$WORK/dry-report.tsv" > /dev/null
grep -a "failed" "$WORK/dry-report.tsv" || true

if [ "$MODE" = "apply" ]; then
	echo "6/6 apply and check"
	rm -f "$WORK/save/borders.sve"
	sim -load game -borders plan.tsv -borders-report applied-report.tsv -saveas save/borders.sve > "$WORK/apply.out" 2>&1
	[ -s "$WORK/save/borders.sve" ] || { echo "no save written, see $WORK/apply.out" >&2; exit 1; }
	echo "buildingdump after.tsv" > "$WORK/dump2.txt"
	sim -load borders -forktest dump2.txt > "$WORK/dump2.out" 2>&1
	python3 "$HERE/check.py" "$WORK/out" "$WORK/after.tsv"
	echo "written: $WORK/save/borders.sve"
fi
