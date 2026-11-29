#!/usr/bin/env bash
#
# Everything that can be checked without a host, in one go, in the order that
# fails fastest.
#
#   tools/verify.sh
#
# Each check answers a question none of the others can:
#
#   build         a FRESH universal Release build. Not the dev build: CMake
#                 latches the architecture list at the first target, so the
#                 only build worth measuring is one configured from nothing.
#   warnings      the fresh build's compiler warnings, ours apart from the
#                 vendored code's: the FFGL SDK and the earshot snapshot are
#                 never patched, so theirs are counted and not failed.
#   table         the committed Planck table recomputes from the CIE 1931
#                 colour-matching functions, byte for byte. The plugin
#                 compiles PlanckTable.h; tools/planck_table.py writes it from
#                 tools/data/ciexyz31_1.csv, whose SHA-256 it checks. The gel
#                 table the same way, from LEE's spectra (tools/gel_table.py).
#   shaders       does every shader compile, through a real GLSL compiler,
#                 before a host has to find out. The shaders are assembled at
#                 run time from one filament library, so the text compiled here
#                 is what `fitest --dump-shaders` writes: the exact strings the
#                 plugin hands the driver. Then a grep for every GLSL 4.10
#                 reserved word used as an identifier, because Apple's compiler
#                 and glslc accept some (`packed`) that Mesa refuses.
#   demo          the browser demo's copy of every shader, and of the tables
#                 it hands them, is still the plugin's, character for character
#                 (demo/tools/check_shaders.py), the colour organ's included;
#                 its WebAssembly (the organ's C++) was built from the sources
#                 as they are now; the music it feeds is fitest's; and no served
#                 file names a microphone API. Says nothing about the page's
#                 hand PORT of the CPU half; only a reader checks that.
#   physics       every harness check, at TWO rasters: 320x180, which is what
#                 CI renders at, and 1280x720. Each reads the plugin's own
#                 filaments through its probes against the stated ODE
#                 integrated in double:
#                   --steady    a constant RMS settles at the power balance,
#                               rated voltage at the rated 2800 K
#                   --colour    the light sits on the Planckian locus and
#                               dimming moves it redward (McCamy's CCT too)
#                   --rise      a cold start follows R( T ), faster than a
#                               constant-R lamp
#                   --fall      switch-off follows T^4 + conduction, not an
#                               exponential
#                   --ripple    triac ripple at exactly 2 x mains, bigger on a
#                               small lamp than a big one
#                   --resize    an output resize and a grid change mid-fade
#                               keep every temperature
#                 and the colour organ's:
#                   --firing      a steady control's lamp RMS follows the
#                                 phase-control closed form
#                   --organstep   a step of control from cold follows the
#                                 lamp's ODE through the cut sine
#                   --organframes the music at 30, 60 and 144 fps agrees
#                   --organclock  the music with the host clock 5.8 days in
#                   --organresize a resize and a regrid mid-music
#                   --organcolour each filament's light is its own gel's
#                   --organdevices the device menu, states and lamp, on a
#                                 scripted backend
#                 and what a host does that a synthetic clock does not:
#                   --handover  the host's clock undeclared, in Resolume's
#                               milliseconds, paced at real time: the unit
#                               voted, and the frame the plugin hands over
#                               from its steady clock steps by the host's step
#                   --glstate   a dirtied host GL state is as it was after
#                               every draw, and draws the default's picture
#                   --alpha     premultiplied in and out, the organ's status
#                               lamp over a keyed clip included
#                   --negative  every lamp and organ check FAILS on a perturbed
#                               model (the three host checks are proven
#                               against the code before them instead)
#                 and again on Apple's SOFTWARE renderer (CI's), which is not
#                 bit-repeatable.
#   organ (no GL) --crossover (each band's -6.02 dB point at its corner) and
#                 --detector (ETI 428's release, the gains in dB of voltage).
#   coreaudio     with the organ off, nothing reaches earshot or CoreAudio:
#                 the REAL backend, in a process of its own.
#   construct     the first constructor in a process takes microseconds and
#                 touches no disk; the log's folder is made on its first line,
#                 a quote in its name and all. Its own process.
#   organ off     with the organ off the plugin is the one before it: this
#                 build against a build of $ORGAN_OFF_REF, the same frames,
#                 the same pipe bytes, the same first 19 parameters.
#   repeats       each instant drawn three times, as Resolume draws the
#                 preview, the output and a thumbnail, is one draw's picture
#                 byte for byte: --out and --pipe, organ off and on.
#   pipe          the fleet's frame contract, plus what a closed stdout (exit
#                 1, not SIGPIPE's 141), an unknown cue, a stepped option, a
#                 stepped boolean and a ramped slider do; the first and the
#                 third again with the organ on.
#   sweep         does every control change the picture. A GLSL uniform whose
#                 name does not match the C++ is ignored without a word.
#   bench         the render cost and the state held, organ off and on,
#                 for the record.
#   registration  does the bundle contain a plugin at all -- a file-scope
#                 CFFGLPluginInfo nothing names, which a linker may drop while
#                 still producing a bundle that loads and exports plugMain.
#   lipo          is the build really universal.
#   plist         does CFBundleExecutable name the binary that is on disk.
#   codesign      the exact command the release job runs, against a copy.
#   oxbow         a real FFGL host loads the bundle and reports the name, id
#                 and type it sees -- the name field is not null-terminated
#                 and a host truncates silently past 16 characters.
#
set -uo pipefail

cd "$(dirname "$0")/.."

# oxbow, the FFGL test host. It sits beside this repo's checkout -- and from
# a git worktree `..` is the worktrees folder, not Projects/resolume, so the
# main checkout is found through git's common dir as well. OXBOW names the
# binary outright.
OXBOW_REPO=""
for candidate in "../oxbow" \
                 "$(dirname "$(git rev-parse --path-format=absolute --git-common-dir 2>/dev/null)")/../oxbow"; do
	if [ -d "$candidate/build" ]; then
		OXBOW_REPO="$candidate"
		break
	fi
done
OXBOW_REPO="${OXBOW_REPO:-../oxbow}"

BUILD="${BUILD:-build-universal}"
failures=0

step() { printf '\n\033[1m== %s\033[0m\n' "$1"; }
pass() { printf '   \033[32mok\033[0m   %s\n' "$1"; }
fail() { printf '   \033[31mFAIL\033[0m %s\n' "$1"; failures=$(( failures + 1 )); }

step "build (fresh universal Release, $BUILD)"
rm -rf "$BUILD"
buildlog=$( mktemp )
if cmake -B "$BUILD" -DCMAKE_BUILD_TYPE=Release >"$buildlog" 2>&1 \
   && cmake --build "$BUILD" --parallel >>"$buildlog" 2>&1; then
	pass "builds"
else
	fail "build failed -- run: cmake -B $BUILD -DCMAKE_BUILD_TYPE=Release && cmake --build $BUILD"
	grep -E 'error|Error' "$buildlog" | head -12 | sed 's/^/      /'
	exit 1
fi

FITEST="$BUILD/fitest"

# The FFGL SDK (a submodule) and the earshot snapshot (external/earshot/
# SNAPSHOT) are never patched, so a warning in either is counted, not failed.
# Anything else is ours.
step "warnings"
ours=$( grep -E 'warning:' "$buildlog" | grep -v '/external/' | sort -u || true )
ffglw=$( grep -E 'warning:' "$buildlog" | grep '/external/ffgl/' | sort -u | grep -c . || true )
earw=$( grep -E 'warning:' "$buildlog" | grep '/external/earshot/' | sort -u | grep -c . || true )
if [ -z "$ours" ]; then
	pass "no compiler warning in our code (vendored, not ours to fix: $ffglw in the FFGL SDK, $earw in the earshot snapshot)"
else
	fail "compiler warnings in our code:"
	printf '%s\n' "$ours" | head -20 | sed 's/^/      /'
fi
rm -f "$buildlog"

step "table"
if out=$(python3 tools/planck_table.py --check 2>&1); then
	pass "$out"
else
	fail "$out"
fi
if out=$(python3 tools/gel_table.py --check 2>&1); then
	pass "$out"
else
	fail "$out"
fi

#---------------------------------------------------------------------------
# Every shader, through a real GLSL compiler.
#
# --target-env=opengl4.5 with -fauto-map-locations: glslc targets SPIR-V, which
# demands an explicit layout( location ) on every uniform and varying. Those are
# Vulkan rules and not GLSL ones, and without the flag every shader "fails" for
# reasons that have nothing to do with the code.
#
# glslc is optional -- `brew install shaderc` -- so a machine without it skips
# rather than fails. No shaders at all is a FAILURE: it means the dump broke.
#---------------------------------------------------------------------------
step "shaders"
dir="$( mktemp -d )"
"$FITEST" --dump-shaders "$dir" >/dev/null
if ! command -v glslc >/dev/null 2>&1; then
	printf '   skipped: glslc not installed (brew install shaderc)\n'
else
	n=0; bad=0
	for shader in "$dir"/*.vert "$dir"/*.frag; do
		[ -e "$shader" ] || continue
		n=$(( n + 1 ))
		if ! glslc --target-env=opengl4.5 -fauto-map-locations "$shader" -o /dev/null 2>"$dir/err"; then
			printf '   %s does not compile\n' "$( basename "$shader" )"
			sed "s|$dir/||; s|^|      |" "$dir/err"
			bad=$(( bad + 1 ))
		fi
	done
	if [ "$n" -eq 0 ]; then
		fail "no shaders were dumped"
	elif [ "$bad" -eq 0 ]; then
		pass "all $n shaders compile"
	else
		fail "$bad of $n shaders do not compile"
	fi
fi
# The GLSL 4.10 reserved words (s3.6 of the spec: keywords reserved for future
# use, plus the ones the fleet has been bitten by) as identifiers. Apple's
# compiler and glslc accept `packed`; Mesa's llvmpipe, which the Arena gate
# runs on, does not. Matched as whole words followed by something an
# identifier is followed by, on lines that are not comments.
reserved='common|partition|active|asm|class|union|enum|typedef|template|this|packed|resource|goto|inline|noinline|public|static|extern|external|interface|long|short|half|fixed|unsigned|superp|input|output|hvec2|hvec3|hvec4|fvec2|fvec3|fvec4|sampler3DRect|filter|sizeof|cast|namespace|using|row_major|patch|sample|subroutine'
hits=$( cat "$dir"/*.vert "$dir"/*.frag | sed 's|//.*||' | grep -nwE "($reserved)" | grep -vE '^\s*$' || true )
if [ -z "$hits" ]; then
	pass "no GLSL 4.10 reserved word used as an identifier"
else
	fail "a GLSL 4.10 reserved word appears in a shader:"
	printf '%s\n' "$hits" | sed 's/^/      /'
fi
rm -rf "$dir"

#---------------------------------------------------------------------------
# The browser demo's copy of every shader, and of the lamp's tables and the
# Planck table it hands them, is the plugin's, character for character, and
# so are the colour organ's passes and gel table in demo/organ.js. A drifted
# comment counts. A shader change here means
# `python3 demo/tools/sync_shaders.py`, never a hand edit of demo/plugin.js
# or demo/organ.js. The organ's audio half on the page is source/Organ.cpp
# and earshot compiled to demo/filament-organ.wasm: a change to any file that
# went in (demo/wasm/inputs.sha256) means `demo/tools/build-wasm.sh` (needs
# emscripten). The check also holds the glue's music to tools/fitest/Organ.inc
# and fails if a served file names getUserMedia, enumerateDevices or
# mediaDevices. It says nothing about the page's PORT of the CPU half; only a
# reader checks that.
#---------------------------------------------------------------------------
step "demo shaders"
if [ -f demo/tools/check_shaders.py ]; then
	if out=$(python3 demo/tools/check_shaders.py 2>&1); then
		pass "$( printf '%s\n' "$out" | tail -1 )"
	else
		fail "the demo has drifted from source/ -- run: python3 demo/tools/sync_shaders.py (shaders, tables) or demo/tools/build-wasm.sh (the organ's .wasm)"
		printf '%s\n' "$out" | grep -v '^ok ' | tail -12
	fi
else
	printf '   skipped: no demo/\n'
fi

PHYSICS="steady colour rise fall ripple resize firing organstep organframes organclock organresize organcolour organdevices handover glstate alpha negative"
for size in 320x180 1280x720; do
	step "physics at $size"
	for check in $PHYSICS; do
		if out=$("$FITEST" --$check --size $size 2>&1); then
			pass "fitest --$check: $( printf '%s\n' "$out" | grep -v '^$' | tail -1 )"
		else
			fail "fitest --$check at $size"
			printf '%s\n' "$out" | sed 's/^/      /'
		fi
	done
done

# The whole physics list again on Apple's SOFTWARE renderer, which is what
# GitHub's macOS runners have. It is not repeatable at the last bit (repousse's
# resize check failed CI by one ulp), so a check that asserts exactness on this
# Mac's GPU is found here before CI finds it.
step "physics at 320x180 on the software renderer (CI's)"
for check in $PHYSICS; do
	if out=$(FITEST_RENDERER=software "$FITEST" --$check --size 320x180 2>&1); then
		pass "fitest --$check (software): $( printf '%s\n' "$out" | grep -v '^$' | tail -1 )"
	else
		fail "fitest --$check at 320x180 on the software renderer -- run: FITEST_RENDERER=software $FITEST --$check --size 320x180"
		printf '%s\n' "$out" | sed 's/^/      /'
	fi
done

step "names"
if out=$("$FITEST" --names 2>&1); then
	pass "$( printf '%s\n' "$out" | grep -v '^$' | tail -1 )"
else
	fail "fitest --names"
	printf '%s\n' "$out" | sed 's/^/      /'
fi

step "organ (no GL)"
for check in crossover detector; do
	if out=$("$FITEST" --$check 2>&1); then
		pass "fitest --$check: $( printf '%s\n' "$out" | grep -v '^$' | tail -1 )"
	else
		fail "fitest --$check"
		printf '%s\n' "$out" | sed 's/^/      /'
	fi
done

# Alone in its process: its claim is that nothing in the process has loaded
# CoreAudio, and every other organ check runs earshot (on a scripted backend).
step "coreaudio (organ off, the real backend, its own process)"
if out=$("$FITEST" --coreaudio --size 320x180 2>&1); then
	printf '%s\n' "$out" | grep -E '^   ok' | sed 's/^   ok   /   ok   /'
	pass "fitest --coreaudio: $( printf '%s\n' "$out" | grep -v '^$' | tail -1 )"
else
	fail "fitest --coreaudio"
	printf '%s\n' "$out" | sed 's/^/      /'
fi

# Alone in its process too: it times the FIRST constructor in the process.
step "construct (its own process)"
if out=$("$FITEST" --construct 2>&1); then
	printf '%s\n' "$out" | grep -E '^   ok' | sed 's/^   ok   /   ok   /'
	pass "fitest --construct: $( printf '%s\n' "$out" | grep -v '^$' | tail -1 )"
else
	fail "fitest --construct"
	printf '%s\n' "$out" | sed 's/^/      /'
fi

#---------------------------------------------------------------------------
# Organ off is the plugin before the organ. A build of ORGAN_OFF_REF (the
# commit the organ branched from) renders the same cards, pipes the same
# bytes and declares the same first 19 parameters as this build with the
# organ off -- and with every organ control moved while it is off. Same
# Mac, same GPU, same compiler: expected bit-exact, and compared bit-exact.
#---------------------------------------------------------------------------
ORGAN_OFF_REF="${ORGAN_OFF_REF:-91bef09}"
step "organ off against $ORGAN_OFF_REF"
ref=$( mktemp -d )
# git archive leaves the FFGL submodule an empty folder: the SDK is linked in.
if git archive "$ORGAN_OFF_REF" 2>/dev/null | tar -x -C "$ref" 2>/dev/null \
   && { rmdir "$ref/external/ffgl" 2>/dev/null || true; } \
   && ln -s "$PWD/external/ffgl" "$ref/external/ffgl" \
   && cmake -S "$ref" -B "$ref/build" -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES=arm64 >/dev/null 2>&1 \
   && cmake --build "$ref/build" --target fitest --parallel >/dev/null 2>&1; then
	REF="$ref/build/fitest"
	same_png() {  # same_png A.png B.png: identical RGBA
		python3 - "$1" "$2" <<'PY'
import sys
sys.path.insert(0, "tools")
import sweep
a, b = (open(p, "rb").read() for p in sys.argv[1:3])
sys.exit(0 if sweep.pixels(a) == sweep.pixels(b) else 1)
PY
	}
	moved=( --set "Crossover Low=0" --set "Crossover High=1" --set "Bass Gain=1" --set "Mid Gain=0" --set "Treble Gain=0.3"
	        --set "Bass Gel=5" --set "Mid Gel=8" --set "Treble Gel=3" --set "Audio Input=1" --set "Status Lamp=0" )
	n=0; bad=0
	for case in "320x180|" "1280x720|" "320x180|Gels=1,Glass=2,Wattage=1" "320x180|Pixel Mode=1,Mains=1,Dimmer=2" \
	            "640x360|Columns=160,Rows=90,Gap=0,Glow=1,Bloom=1,Exposure=1" "96x54|Columns=4,Rows=2,Ambient Temp=1,Mix=0.5,Glass=1"; do
		size=${case%%|*}; sets=${case#*|}
		args=()
		IFS=',' read -r -a pairs <<<"$sets"
		for pair in "${pairs[@]}"; do [ -n "$pair" ] && args+=( --set "$pair" ); done
		"$REF" --out "$ref/a.png" --size "$size" --frames 40 "${args[@]}" >/dev/null 2>&1
		FILAMENT_NO_DEVICES=1 "$FITEST" --out "$ref/b.png" --size "$size" --frames 40 "${args[@]}" >/dev/null 2>&1
		FILAMENT_NO_DEVICES=1 "$FITEST" --out "$ref/c.png" --size "$size" --frames 40 "${args[@]}" "${moved[@]}" >/dev/null 2>&1
		for got in b c; do
			n=$(( n + 1 ))
			if ! same_png "$ref/a.png" "$ref/$got.png"; then
				bad=$(( bad + 1 ))
				printf '      differs: %s %s%s\n' "$size" "${sets:-defaults}" "$( [ $got = c ] && printf ', organ controls moved' )"
			fi
		done
	done
	# And on the software renderer (CI's), defaults at CI's raster.
	FITEST_RENDERER=software "$REF" --out "$ref/a.png" --size 320x180 --frames 40 >/dev/null 2>&1
	FITEST_RENDERER=software FILAMENT_NO_DEVICES=1 "$FITEST" --out "$ref/b.png" --size 320x180 --frames 40 "${moved[@]}" >/dev/null 2>&1
	n=$(( n + 1 ))
	if ! same_png "$ref/a.png" "$ref/b.png"; then
		bad=$(( bad + 1 ))
		printf '      differs: 320x180 defaults on the software renderer, organ controls moved\n'
	fi
	if [ "$bad" -eq 0 ]; then
		pass "$n renders (6 settings at 4 rasters, organ controls moved and not, and one on the software renderer): every pixel the same as $ORGAN_OFF_REF's"
	else
		fail "$bad of $n organ-off renders differ from $ORGAN_OFF_REF's"
	fi
	# The comparison's negative control: the same render with the organ on
	# must differ, or the comparison is not looking at the picture.
	"$REF" --out "$ref/a.png" --size 320x180 --frames 40 >/dev/null 2>&1
	FILAMENT_NO_DEVICES=1 "$FITEST" --out "$ref/b.png" --size 320x180 --frames 40 --set Organ=1 >/dev/null 2>&1
	if same_png "$ref/a.png" "$ref/b.png"; then
		fail "the comparison's negative control: the organ on rendered the same as $ORGAN_OFF_REF -- the comparison sees nothing"
	else
		pass "its negative control: the same render with the organ on differs"
	fi
	# A moving source through --pipe: 30 frames, byte for byte.
	python3 -c "
import sys
W, H = 64, 36
out = bytearray()
for f in range(30):
    for y in range(H):
        for x in range(W):
            out += bytes(((x * 4 + f * 7) % 256, (y * 7 + f * 3) % 256, ((x + y) * 3 + f * 11) % 256, 255))
sys.stdout.buffer.write(out)" > "$ref/in.raw"
	"$REF" --pipe --size 64x36 < "$ref/in.raw" > "$ref/a.raw" 2>/dev/null
	FILAMENT_NO_DEVICES=1 "$FITEST" --pipe --size 64x36 < "$ref/in.raw" > "$ref/b.raw" 2>/dev/null
	if [ -s "$ref/a.raw" ] && cmp -s "$ref/a.raw" "$ref/b.raw"; then
		pass "--pipe, 30 moving frames at 64x36: the same $( wc -c < "$ref/b.raw" | tr -d ' ' ) bytes"
	else
		fail "--pipe output differs from $ORGAN_OFF_REF's"
	fi
	# The v0.1.0 composition's parameters: the same 19, in the same places.
	"$REF" --list 2>/dev/null | head -20 > "$ref/a.list"
	FILAMENT_NO_DEVICES=1 "$FITEST" --list 2>/dev/null | head -20 > "$ref/b.list"
	if [ "$( wc -l < "$ref/a.list" )" -eq 20 ] && cmp -s "$ref/a.list" "$ref/b.list"; then
		pass "--list: parameters 0-18 identical (index, name, kind, default, range); the organ's are appended"
	else
		fail "the first 19 parameters differ from $ORGAN_OFF_REF's"
		diff "$ref/a.list" "$ref/b.list" | sed 's/^/      /'
	fi
else
	fail "could not build $ORGAN_OFF_REF for the comparison"
fi
rm -rf "$ref"

#---------------------------------------------------------------------------
# --pipe, in the fleet's frame format. Two and a half frames in must be exactly
# two frames out and a clean exit -- a partial frame is the end of the stream,
# never a frame -- and a cue naming no parameter must be refused rather than
# silently doing nothing to the wall.
#---------------------------------------------------------------------------
step "pipe"
W=64; H=36
frame=$(( W * H * 4 ))
raw=$( mktemp ); cues=$( mktemp ); out=$( mktemp )
head -c $(( frame * 5 / 2 )) /dev/zero > "$raw"
got=$( "$FITEST" --pipe --size ${W}x${H} < "$raw" 2>/dev/null | wc -c | tr -d ' ' )
status=${PIPESTATUS[0]}
if [ "$status" -eq 0 ] && [ "$got" = "$(( frame * 2 ))" ]; then
	pass "2.5 frames in, exactly 2 frames out, clean exit"
else
	fail "2.5 frames in gave $got bytes out (want $(( frame * 2 ))), exit $status"
fi
got=$( "$FITEST" --pipe --size ${W}x${H} --set Organ=1 < "$raw" 2>/dev/null | wc -c | tr -d ' ' )
status=${PIPESTATUS[0]}
if [ "$status" -eq 0 ] && [ "$got" = "$(( frame * 2 ))" ]; then
	pass "organ on: 2.5 frames in, exactly 2 frames out, clean exit"
else
	fail "organ on: 2.5 frames in gave $got bytes out (want $(( frame * 2 ))), exit $status"
fi
# Read from a file, not a pipe: a writer killed by SIGPIPE would fail the
# pipeline whatever fitest did, and the refusal would pass for the wrong reason.
printf '0 No Such Control 0.5\n' > "$cues"
"$FITEST" --pipe --size ${W}x${H} --script "$cues" < "$raw" >/dev/null 2>&1
status=$?
if [ "$status" -eq 2 ]; then
	pass "a cue naming no parameter is refused (exit 2)"
else
	fail "a cue naming no parameter gave exit $status, not 2"
fi
# A reader that hangs up early (`| head -c 1`, ffmpeg dying) must end the run
# with exit 1 and a message, not SIGPIPE's silent 141.
head -c $(( frame * 20 )) /dev/zero > "$raw"
"$FITEST" --pipe --size ${W}x${H} < "$raw" 2>/dev/null | head -c 1 >/dev/null
status=${PIPESTATUS[0]}
if [ "$status" -eq 1 ]; then
	pass "a closed stdout ends the run with exit 1, not SIGPIPE"
else
	fail "a closed stdout gave exit $status, not 1"
fi
"$FITEST" --pipe --size ${W}x${H} --set Organ=1 < "$raw" 2>/dev/null | head -c 1 >/dev/null
status=${PIPESTATUS[0]}
if [ "$status" -eq 1 ]; then
	pass "organ on: a closed stdout ends the run with exit 1, not SIGPIPE"
else
	fail "organ on: a closed stdout gave exit $status, not 1"
fi
# A failed render ends the run with exit 1 too.
"$FITEST" --pipe --size ${W}x${H} --fail-render-at 3 < "$raw" >/dev/null 2>&1
status=$?
if [ "$status" -eq 1 ]; then
	pass "a failed render ends the run with exit 1"
else
	fail "a failed render gave exit $status, not 1"
fi
# An option STEPS between cues. The filaments are warming frame by frame, so
# no two frames of a run are alike; instead each frame is compared with the
# same frame of a run that held one value throughout. Glass 0 at frame 0 and
# 2 at frame 4: frames 0-3 must be the Clear run's, 4-5 the Amber run's. A
# ramp would put Frosted (1) on frame 2 and match neither.
python3 -c "import sys; sys.stdout.buffer.write(bytes([200,200,200,255]) * ($W * $H * 6))" > "$raw"
steps() {  # steps NAME A B : scripted A->B at frame 4 against constant A and constant B
	printf '0 %s %s\n4 %s %s\n' "$1" "$2" "$1" "$3" > "$cues"
	"$FITEST" --pipe --size ${W}x${H} --script "$cues" < "$raw" > "$out" 2>/dev/null
	"$FITEST" --pipe --size ${W}x${H} --set "$1=$2" < "$raw" > "$out.a" 2>/dev/null
	"$FITEST" --pipe --size ${W}x${H} --set "$1=$3" < "$raw" > "$out.b" 2>/dev/null
	python3 - "$out" "$out.a" "$out.b" $frame <<'PY'
import sys
s, a, b = (open(p, 'rb').read() for p in sys.argv[1:4]); n = int(sys.argv[4])
f = lambda d, i: d[i * n:(i + 1) * n]
ok = len(s) == 6 * n and all(f(s, i) == f(a, i) for i in range(4)) and all(f(s, i) == f(b, i) for i in (4, 5)) and f(a, 2) != f(b, 2)
sys.exit(0 if ok else 1)
PY
}
if steps Glass 0 2; then
	pass "an option cue steps (frames 0-3 Clear, 4-5 Amber), no ramp between"
else
	fail "an option cue did not step -- see the loadScript/valueAt kinds in tools/fitest/main.cpp"
fi
if steps "Pixel Mode" 0 1; then
	pass "a boolean cue steps (frames 0-3 bulbs, 4-5 pixels)"
else
	fail "a boolean cue did not step"
fi
# A slider RAMPS: Glow 0 at frame 0 and 1 at frame 4 puts 0.5 on frame 2.
printf '0 Glow 0\n4 Glow 1\n' > "$cues"
"$FITEST" --pipe --size ${W}x${H} --script "$cues" < "$raw" > "$out" 2>/dev/null
"$FITEST" --pipe --size ${W}x${H} --set "Glow=0.5" < "$raw" > "$out.a" 2>/dev/null
if python3 - "$out" "$out.a" $frame <<'PY'
import sys
s, a = (open(p, 'rb').read() for p in sys.argv[1:3]); n = int(sys.argv[3])
sys.exit(0 if len(s) == 6 * n and s[2 * n:3 * n] == a[2 * n:3 * n] else 1)
PY
then
	pass "a slider cue ramps (Glow 0 -> 1 over frames 0-4 is 0.5 on frame 2)"
else
	fail "a slider cue did not ramp"
fi
rm -f "$out.a" "$out.b"
rm -f "$raw" "$cues" "$out"

#---------------------------------------------------------------------------
# Repeats. Resolume draws each instant two or three times -- the preview, the
# output, a thumbnail -- with SetTime handing over the same time. A repeat
# must draw what the instant's first draw drew and advance nothing, so three
# draws an instant are one draw's picture, byte for byte. A frame of no length
# used to write the filaments' INSTANT light over the shutter's average: the
# phase-cut 10 W wall (the biggest ripple) and the organ show it most.
#---------------------------------------------------------------------------
step "repeats (each instant drawn three times, as Resolume does)"
rep=$( mktemp -d )
same_pixels() {  # same_pixels A.png B.png: identical RGBA
	python3 - "$1" "$2" <<'PY'
import sys
sys.path.insert(0, "tools")
import sweep
a, b = (open(p, "rb").read() for p in sys.argv[1:3])
sys.exit(0 if sweep.pixels(a) == sweep.pixels(b) else 1)
PY
}
n=0; bad=0
for sets in "" "Dimmer=2,Wattage=0" "Gels=1,Glow=1,Bloom=1,Pixel Mode=1" "Organ=1" "Organ=1,Mix=0.5,Columns=160,Rows=90"; do
	args=()
	IFS=',' read -r -a pairs <<<"$sets"
	for pair in "${pairs[@]}"; do [ -n "$pair" ] && args+=( --set "$pair" ); done
	FILAMENT_NO_DEVICES=1 "$FITEST" --out "$rep/once.png" --size 320x180 --frames 40 "${args[@]}" >/dev/null 2>&1
	FILAMENT_NO_DEVICES=1 "$FITEST" --out "$rep/thrice.png" --size 320x180 --frames 40 --repeat 3 "${args[@]}" >/dev/null 2>&1
	n=$(( n + 1 ))
	if [ ! -s "$rep/once.png" ] || ! same_pixels "$rep/once.png" "$rep/thrice.png"; then
		bad=$(( bad + 1 ))
		printf '      differs: %s\n' "${sets:-defaults}"
	fi
	rm -f "$rep/once.png" "$rep/thrice.png"
done
if [ "$bad" -eq 0 ]; then
	pass "--out, $n settings (organ off and on, triac, gels, pixels, the largest grid): three draws an instant render one draw's picture"
else
	fail "$bad of $n renders differ drawn three times an instant -- run: $FITEST --out /tmp/a.png --repeat 3"
fi
python3 -c "
import sys
W, H = 64, 36
out = bytearray()
for f in range(30):
    for y in range(H):
        for x in range(W):
            out += bytes(((x * 4 + f * 7) % 256, (y * 7 + f * 3) % 256, ((x + y) * 3 + f * 11) % 256, 255))
sys.stdout.buffer.write(out)" > "$rep/in.raw"
for organ in 0 1; do
	FILAMENT_NO_DEVICES=1 "$FITEST" --pipe --size 64x36 --set Organ=$organ < "$rep/in.raw" > "$rep/once.raw" 2>/dev/null
	FILAMENT_NO_DEVICES=1 "$FITEST" --pipe --size 64x36 --set Organ=$organ --repeat 3 < "$rep/in.raw" > "$rep/thrice.raw" 2>/dev/null
	if [ -s "$rep/once.raw" ] && cmp -s "$rep/once.raw" "$rep/thrice.raw"; then
		pass "--pipe, 30 moving frames, organ $( [ $organ = 1 ] && echo on || echo off ): drawn three times an instant, the same $( wc -c < "$rep/once.raw" | tr -d ' ' ) bytes"
	else
		fail "--pipe, organ $( [ $organ = 1 ] && echo on || echo off ): three draws an instant differ from one"
	fi
done
rm -rf "$rep"

step "sweep"
if out=$(python3 tools/sweep.py --binary "$FITEST" 2>/dev/null); then
	pass "$( printf '%s\n' "$out" | tail -1 )"
else
	fail "tools/sweep.py reports a dead control"
	printf '%s\n' "$out" | grep -E '^DEAD|DEAD CONTROLS' | sed 's/^/      /'
fi

step "bench (for the record)"
printf '   organ off:\n'
"$FITEST" --bench --frames 60 2>&1 | sed -n '3,6p' | sed 's/^/   /'
printf '   organ on (the synthetic track through feed()):\n'
"$FITEST" --bench --frames 60 --set Organ=1 2>&1 | sed -n '3,6p' | sed 's/^/   /'

BUNDLE="$BUILD/Filament.bundle"
BIN="$BUNDLE/Contents/MacOS/Filament"

if [ "$(uname)" = "Darwin" ] && [ -d "$BUNDLE" ]; then
	step "registration"
	# `nm ... | grep -q X` FAILS when grep FINDS its match under `set -o pipefail`:
	# grep exits at once, nm takes SIGPIPE, and the pipeline reports failure.
	# Capture and match instead of piping.
	syms=$(nm -gU "$BIN" 2>/dev/null)
	case "$syms" in
		*_plugMain*) pass "exports plugMain" ;;
		*) fail "no plugMain -- the bundle contains no plugin" ;;
	esac

	step "lipo"
	archs=$(lipo -archs "$BIN" 2>/dev/null)
	case "$archs" in *arm64*) pass "arm64 present" ;; *) fail "no arm64 (got: $archs)" ;; esac
	case "$archs" in *x86_64*) pass "x86_64 present" ;; *) fail "no x86_64 (got: $archs) -- a universal build was asked for" ;; esac

	step "plist"
	exe=$(/usr/libexec/PlistBuddy -c "Print :CFBundleExecutable" "$BUNDLE/Contents/Info.plist" 2>/dev/null)
	ident=$(/usr/libexec/PlistBuddy -c "Print :CFBundleIdentifier" "$BUNDLE/Contents/Info.plist" 2>/dev/null)
	if [ -n "$exe" ] && [ -f "$BUNDLE/Contents/MacOS/$exe" ]; then
		pass "CFBundleExecutable ($exe) is on disk"
	else
		fail "CFBundleExecutable is '$exe' but no such binary exists -- codesign will fail after the tag"
	fi
	if [ "$ident" = "com.stoatworks.ffgl.filament" ]; then
		pass "CFBundleIdentifier is $ident"
	else
		fail "CFBundleIdentifier is '$ident'"
	fi

	step "codesign"
	tmp=$(mktemp -d)
	cp -R "$BUNDLE" "$tmp/" 2>/dev/null
	if codesign --force --sign - --timestamp=none "$tmp/Filament.bundle" >/dev/null 2>&1; then
		pass "ad-hoc signs (the command the release job runs)"
	else
		fail "ad-hoc signing failed"
	fi
	rm -rf "$tmp"

	step "oxbow"
	OXBOW="${OXBOW:-$OXBOW_REPO/build/oxbow}"
	if [ -x "$OXBOW" ]; then
		# A host sweeping the controls could switch the organ on: no device
		# list, no device opened, whatever it does.
		export FILAMENT_NO_DEVICES=1
		probe=$("$OXBOW" probe "$BUNDLE" 2>&1)
		for want in "name:        SW Filament" "id:          FI01" "type:        effect"; do
			case "$probe" in
				*"$want"*) pass "host sees '$want'" ;;
				*) fail "host does not see '$want' -- see: $OXBOW probe $BUNDLE" ;;
			esac
		done
		self=$("$OXBOW" selftest "$BUNDLE" 2>&1)
		case "$self" in
			*"selftest:    PASS"*) pass "instantiates through plugMain and renders 120 frames" ;;
			*) fail "oxbow selftest did not pass -- see: $OXBOW selftest $BUNDLE" ;;
		esac
	else
		printf '   skipped: oxbow not built at %s\n' "$OXBOW"
	fi
fi

# ---------------------------------------------------------------------------
# Arena presets: the XML compiled into the plugin (presets/arena/**.xml) must be
# what presets/arena.json says, built by the fleet kit in
# stoatworks-backend/resolume-presets. The kit lives outside this repo, so a
# machine without the backend checkout skips the check.
# ---------------------------------------------------------------------------
step "Arena presets"
KIT="${ARENA_PRESETS_KIT:-$HOME/Projects/infrastructure/stoatworks-backend/resolume-presets/arena_presets.py}"
if [[ ! -f "$KIT" ]]; then
	printf '   skipped: no kit at %s -- presets/arena/**.xml is UNCHECKED\n' "$KIT"
elif python3 "$KIT" build . --check >/dev/null 2>&1; then
	pass "presets/arena/**.xml agrees with presets/arena.json"
else
	fail "presets/arena/**.xml is stale: run $KIT build ."
fi

printf '\n'
if [ "$failures" -eq 0 ]; then
	printf '\033[32mall checks passed\033[0m\n'
else
	printf '\033[31m%d check(s) failed\033[0m\n' "$failures"
fi
exit $(( failures > 0 ? 1 : 0 ))
