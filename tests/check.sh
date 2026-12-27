#!/bin/bash
# Everything that DESIGN.md promises about the code: tests/check.sh [WORKDIR]
set -uo pipefail
cd "$(dirname "$0")/.." || exit 2
W=${1:-$HOME/.cache/dybbuk-work/check}; mkdir -p "$W"; bad=0
part() { # NAME COMMAND...: runs it, shows what it said only when it failed
	local name=$1; shift
	if "$@" > "$W/$name.log" 2>&1; then echo "ok    $name: $(tail -1 "$W/$name.log" | cut -c1-90)"; else echo "FAIL  $name"; grep -E 'error|warning|FAIL|ERROR' "$W/$name.log" | sort -u | head -40; return 1; fi
}
configure() { cmake -S . -B "$W/release" -G Ninja && cmake -S . -B "$W/sanitizers" -G Ninja -DSANITIZE=ON; }
build() { # builds, then runs all test programs side by side
	cmake --build "$W/$1" -j 8 || return
	local test pids=() ok=0
	for test in unit rollback exhaustive damaged luks memory guard; do "$W/$1/$test" "$W/luks-samples" > "$W/$1/$test.txt" 2>&1 & pids+=($!); done
	for test in "${pids[@]}"; do wait "$test" || ok=1; done
	cat "$W/$1"/{unit,rollback,exhaustive,damaged,luks,memory,guard}.txt; awk '/passed,/ { p += $1; f += $3 } END { print p " passed, " f " failed" }' "$W/$1"/{unit,rollback,exhaustive,damaged,luks,memory,guard}.txt
	return $ok
}
# A source is looked at again when it, a header or the rules changed since it was found good.
tidy_one() {
	local ok=$W/tidy-$(basename "$1").ok
	[[ -f $ok && -z $(find "$1" src/*.hpp .clang-tidy CMakeLists.txt -newer "$ok") ]] && return
	touch "$ok.new"; clang-tidy -p "$W/release" --quiet --warnings-as-errors='*' "$1" && mv "$ok.new" "$ok"
}
export -f tidy_one; export W
tidy() { printf '%s
' src/*.cpp | xargs -P 8 -I{} bash -c 'tidy_one {}'; }
layout() { clang-format --dry-run --Werror src/*.cpp src/*.hpp tests/*.cpp tests/*.hpp; }
# Clang names every place that goes through memory without knowing where it ends. There is one, and it has to be: what
# the kernel gives to main().
pointers() {
	local found
	found=$(printf '%s\n' src/*.cpp | xargs -P 4 -I{} clang++ -std=c++23 -Isrc -fsyntax-only -Wunsafe-buffer-usage -Wunsafe-buffer-usage-in-container -Wunsafe-buffer-usage-in-libc-call -Wdangling {} 2>&1 | grep -E 'warning:|error:' | sort -u)
	echo "$found"; [[ $(grep -c . <<< "$found") == 1 && $found == src/main.cpp:*std::span* ]] || return 1
	# Copies that do not look at the size of the target, and memory that nobody owns.
	! grep -nE 'ranges::copy\(|copy_n\(|memcpy|memmove|strcpy|sprintf|[^_]alloca|reinterpret_cast|const_cast|= new |delete [a-z]' src/*.cpp src/*.hpp | grep -v 'src/copying.hpp' || return 1
	echo "one place, and it is known"
}
# GCC 12 to 16 destroy a member twice when a later one throws and it stands in braces in braces that do not name their
# type (GCC PR c++/125771). Clang names all of those (braces PART-OF-THE-PATH NAME SOURCE...): in the sample there are five, in our sources none.
braces() {
	local found where=$1 query=$W/braces-$2.query inner='hasType(hasUnqualifiedDesugaredType(recordType()))'
	local made='anyOf(hasDescendant(cxxConstructExpr()), hasDescendant(cxxBindTemporaryExpr()))' # not the empty "struct stat"
	shift 2
	echo "match initListExpr(isExpansionInFileMatching(\"$where\"), $inner, $made, hasParent(initListExpr($inner)))" > "$query"
	found=$(printf '%s\n' "$@" | xargs -P 4 -I{} clang-query -f "$query" {} -- -std=c++23 -Isrc 2>&1) || { echo "$found"; return 1; }
	{ grep -E '^/.*(note|error):' <<< "$found" || true; } | cut -d: -f1,2 | sort -u
}
nested_braces() {
	local sample ours
	cat > "$W/braces.cpp" <<-'E'
		struct A { A(); A(const A&); ~A(); };
		A make();
		struct Inner { A a; int n = 0; };
		struct Outer { Inner i; A b; };
		struct Deep { Outer o; A c; };
		void named() { Outer o{.i = {.a = make(), .n = 0}, .b = make()}; }
		void plain(int n) { Outer o{{make(), n}, make()}; }
		void left_out() { Outer o = {{make()}, make()}; }
		void deep() { Deep d{{Inner{make(), 0}, make()}, make()}; }
		void elided() { Outer o = {make(), 0, make()}; }
		void right() { Outer o{.i = Inner{.a = make(), .n = 0}, .b = make()}; Inner all[2] = {{make()}, {make()}}; }
	E
	sample=$(braces braces.cpp sample "$W/braces.cpp") && ours=$(braces '/src/' ours src/*.cpp) || { echo "error: $sample $ours"; return 1; }
	[[ $(cut -d: -f2 <<< "$sample" | paste -sd,) == 10,6,7,8,9 ]] || { echo "error: the sample gives $sample"; return 1; }
	[[ -z $ours ]] || { sed 's/$/: error: braces in braces without the name of their type/' <<< "$ours"; return 1; }
	echo "none in our sources, all five in the sample"
}
# Nothing calls itself (clang-tidy looks after that), so all functions together, each once, are more than ever is on
# the stack. It has 8 MiB, that of a thread 256 KiB.
stack() {
	rm -rf "$W/stack"; mkdir -p "$W/stack"
	printf '%s\n' src/*.cpp | xargs -P 4 -I{} bash -c 'g++ -std=c++23 -O2 -Isrc -D_GLIBCXX_ASSERTIONS -fstack-usage -c "$1" -o "$W/stack/$(basename "$1").o"' _ {} || return
	! grep -h '^src/.*dynamic$' "$W"/stack/*.su || return 1 # none of ours takes as much as somebody else says
	awk -F'\t' '{ all += $2; n++; if ($2 > most) most = $2; if (FILENAME ~ /argon2/) thread += $2 } END { printf "all %d functions together take %d KiB, the largest %d, those of the threads %d\n", n, all / 1024, most / 1024, thread / 1024; exit all > 4 * 1048576 || thread > 128 * 1024 }' "$W"/stack/*.su
}
# Threads work only in one place. The sanitizer sees when two of them touch the same without waiting.
threads() {
	g++ -std=c++23 -O1 -g -Isrc -Itests -D_GLIBCXX_ASSERTIONS -fsanitize=thread tests/luks.cpp src/{aes,argon2,files,hash,json,luks,memory,probe,secret,text}.cpp -o "$W/threads" && "$W/threads" "$W/luks-samples"
}
part configure configure || exit 1
part samples tests/luks_samples.sh "$W/luks-samples" || exit 1
running=()
for t in "release build release" "sanitizers build sanitizers" "tidy tidy" "layout layout" "grub-entry tests/grub_entry.sh" "pointers pointers" "braces nested_braces" "stack stack" "threads threads"; do part $t & running+=($!); done
for p in "${running[@]}"; do wait "$p" || bad=1; done
exit $bad
