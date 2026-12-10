#!/usr/bin/env bash
# Zbiera dane do sprawozdania z ćwiczenia nr 4 (Monte Carlo: pole powierzchni bocznej pojazdu).
# Użycie: ./run_experiments.sh [obraz] [katalog_wynikowy]
# Wynik: katalog z plikami CSV i PNG oraz archiwum <katalog>.tar.gz do odesłania.
set -euo pipefail

IMG="${1:-original.png}"
OUT="${2:-results}"
BIN="${BIN:-./carfindr}"
REPS="${REPS:-10}"          # liczba realizacji szumu / losowań dla każdej konfiguracji
SEED0=1000

if [[ ! -f "$IMG" ]]; then
	echo "Brak obrazu: $IMG" >&2
	exit 1
fi

if [[ ! -x "$BIN" ]]; then
	echo "Kompiluję carfindr.c..."
	gcc -O2 -Wall carfindr.c -o carfindr $(sdl2-config --cflags --libs) -lSDL2_image -lm
	BIN=./carfindr
fi

mkdir -p "$OUT"
IMG_ABS="$(cd "$(dirname "$IMG")" && pwd)/$(basename "$IMG")"
BIN_ABS="$(cd "$(dirname "$BIN")" && pwd)/$(basename "$BIN")"

# Wartości lambda = 2^i, i = -8..8
LAMBDAS=()
for i in $(seq -8 8); do
	LAMBDAS+=("$(awk -v i="$i" 'BEGIN { printf "%.10g", 2^i }')")
done

run() { "$BIN_ABS" "$IMG_ABS" "$@"; }

# Plik CSV: nagłówek z pierwszego wywołania, potem tylko dane
csv_init() { run x.png 1 --batch --header --seed 1 | head -n 1 > "$1"; }

echo "== Informacje o środowisku"
{
	echo "date: $(date -Iseconds)"
	echo "uname: $(uname -a)"
	echo "cpu: $(grep -m1 'model name' /proc/cpuinfo 2>/dev/null | cut -d: -f2- | sed 's/^ //' || sysctl -n machdep.cpu.brand_string 2>/dev/null || echo '?')"
	echo "gcc: $(gcc --version | head -n 1)"
	echo "image: $IMG"
	echo "reps: $REPS"
} > "$OUT/env.txt"
cat "$OUT/env.txt"

# --------------------------------------------------------------------------
# 1. Główny eksperyment: lambda x liczba punktów x rozkład, okno 7x7 (R = 3)
#    + klasyczne zliczanie wszystkich M x N pikseli (czas i wynik)
# --------------------------------------------------------------------------
echo "== 1. Lambda x n x rozkład"
F="$OUT/main.csv"; csv_init "$F"
POINTS="100,1000,10000,100000,268800,1000000"
for r in $(seq 1 "$REPS"); do
	seed=$((SEED0 + r))
	run x.png "$POINTS" --batch --seed "$seed" --dist uniform,normal,cauchy >> "$F"   # bez szumu
	for lam in "${LAMBDAS[@]}"; do
		run x.png "$POINTS" "$lam" --batch --seed "$seed" --dist uniform,normal,cauchy >> "$F"
	done
	echo "   realizacja $r/$REPS"
done

# --------------------------------------------------------------------------
# 2. Wpływ uśredniania przed klasyfikacją: R = 0 (oryginalne PPA_dominantChannel), 1, 3, 7
# --------------------------------------------------------------------------
echo "== 2. Promień okna"
F="$OUT/radius.csv"; csv_init "$F"
for R in 0 1 3 7; do
	for r in $(seq 1 "$REPS"); do
		seed=$((SEED0 + r))
		run x.png 10000 --batch --seed "$seed" --radius "$R" >> "$F"
		for lam in "${LAMBDAS[@]}"; do
			run x.png 10000 "$lam" --batch --seed "$seed" --radius "$R" >> "$F"
		done
	done
	echo "   R = $R"
done

# --------------------------------------------------------------------------
# 3. Przypis 1: czy K i L muszą być duże, czy wystarczy duży iloczyn KL?
#    Regularna siatka K x L o stałym KL = 1024 oraz KL = 4096, a także pełna siatka M x N.
# --------------------------------------------------------------------------
echo "== 3. Siatka K x L"
F="$OUT/grid.csv"; csv_init "$F"
GRIDS="grid:1024x1,grid:512x2,grid:256x4,grid:128x8,grid:64x16,grid:32x32,grid:16x64,grid:8x128,grid:4x256,grid:2x512,grid:1x1024"
GRIDS="$GRIDS,grid:64x64,grid:128x32,grid:4096x1,grid:1x4096,grid:672x400"
run x.png 1 --batch --seed 1 --dist "$GRIDS" >> "$F"
for lam in 0.0625 1 16; do
	for r in $(seq 1 "$REPS"); do
		run x.png 1 "$lam" --batch --seed "$((SEED0 + r))" --dist "$GRIDS" >> "$F"
	done
done

# --------------------------------------------------------------------------
# 4. Zadanie z *: P obrazów tego samego pojazdu, cztery strategie
#    (avg = osobne MC i średnia, sum = MC na uśrednionym obrazie,
#     one = jeden obraz, mix = obraz losowany przy każdej próbce), łącznie P*KL próbek
# --------------------------------------------------------------------------
echo "== 4. Wiele obrazów (P)"
F="$OUT/stack.csv"; csv_init "$F"
for lam in 0.00390625 0.0625 0.25 1 4; do
	for P in 1 2 4 8 16; do
		for r in $(seq 1 "$REPS"); do
			run x.png 1000 "$lam" --batch --seed "$((SEED0 + r))" --stack "$P" >> "$F"
		done
	done
	echo "   lambda = $lam"
done

# --------------------------------------------------------------------------
# 5. Przypis 3: różne lambda w kanałach (lampa sodowa: mało światła niebieskiego)
#    wb = 1: dzielenie przez lambda kanału (z balansem bieli), wb = 0: przez średnią
# --------------------------------------------------------------------------
echo "== 5. Różne lambda w kanałach"
F="$OUT/rgb.csv"; csv_init "$F"
for base in 0.25 1 16; do
	for profile in "1,1,1" "1,0.6,0.05" "1,1,0.05" "0.05,1,1"; do
		IFS=, read -r a b c <<< "$profile"
		lr=$(awk -v x="$a" -v l="$base" 'BEGIN { printf "%.10g", x*l }')
		lg=$(awk -v x="$b" -v l="$base" 'BEGIN { printf "%.10g", x*l }')
		lb=$(awk -v x="$c" -v l="$base" 'BEGIN { printf "%.10g", x*l }')
		for r in $(seq 1 "$REPS"); do
			seed=$((SEED0 + r))
			run x.png 10000 --lambda-rgb "$lr,$lg,$lb" --batch --seed "$seed" >> "$F"
			run x.png 10000 --lambda-rgb "$lr,$lg,$lb" --no-wb --batch --seed "$seed" >> "$F"
		done
	done
done

# --------------------------------------------------------------------------
# 6. Obrazy do rysunków (zapisują się w bieżącym katalogu, więc wchodzimy do $OUT)
# --------------------------------------------------------------------------
echo "== 6. Obrazy"
(
	cd "$OUT"
	run nonoise_r3.png 10000 --batch --save --seed 7 > /dev/null
	run nonoise_r0.png 10000 --batch --save --seed 7 --radius 0 > /dev/null
	for i in -8 -6 -4 -2 0 2 4 8; do
		lam=$(awk -v i="$i" 'BEGIN { printf "%.10g", 2^i }')
		run "lam${i}.png" 10000 "$lam" --batch --save --seed 7 > /dev/null
	done
	run lam-2_r0.png 10000 0.25 --batch --save --seed 7 --radius 0 > /dev/null
	run normal.png 10000 --batch --save --seed 7 --dist normal > /dev/null
	run cauchy.png 10000 --batch --save --seed 7 --dist cauchy > /dev/null
	run grid32x32.png 1 --batch --save --seed 7 --dist grid:32x32 > /dev/null
	run sodium_wb.png 10000 --lambda-rgb 1,1,0.05 --batch --save --seed 7 > /dev/null
	run sodium_nowb.png 10000 --lambda-rgb 1,1,0.05 --no-wb --batch --save --seed 7 > /dev/null
	run stack16.png 1000 0.0625 --batch --save --seed 7 --stack 16 > /dev/null
)

tar -czf "$OUT.tar.gz" "$OUT"
echo
echo "Gotowe. Odeślij plik: $OUT.tar.gz"
