# connochie-2026-12-t4v3-ext: Ten strength-4 ternary covering arrays via zero-overhead orbit extensions and chained reductions

Author: Murdo Connochie (ORCID 0009-0003-7793-8216)
AI tools used: yes

## Summary of New Records (Baseline: `chrispbsmolen/ca-tools@main`, commit `ca04425`, 2026-12-13)

Four of Craig Vander Galien's cyclotomic group-orbit arrays in `vandergalien-vetted-a-2026-12` (`CA_336_4_38_3`, `CA_390_4_44_3`, `CA_441_4_49_3`, and `CA_444_4_50_3`) each admit a full additional column at **zero additional rows** once the base matrix is allowed to unfreeze slightly during focused-tabu repair (`CA_336_4_39_3`, `CA_390_4_45_3`, `CA_441_4_50_3`, and `CA_444_4_51_3`). Chaining further column extensions and row reductions from these zero-overhead extensions yields 10 improvements saving 124 rows across `k = 39..54`:

| Array | Previous Table Best (`ca_frame.csv`) | New Size `N` | Improvement | SHA-256 |
| --- | --- | --- | --- | --- |
| `CA_336_4_39_3.txt` | `380` (`k=39`, VERIFIED, `CA_380_4_39_3.txt`, Brynn Bates) | **336** | **-44 rows** | `8a8038b4056c586c46ecc58750647c34ec17d586744c4ffd42e7fd8c1ec007ec` |
| `CA_382_4_40_3.txt` | `384` (`k=40`, VERIFIED, `CA_384_4_40_3.txt`, Murdo Connochie) | **382** | **-2 rows** | `951691c0dd79f3b1b8e8db0c808ec2d1e40b2697c2e5bed240474db6c35ac770` |
| `CA_390_4_45_3.txt` | `408` (`k=45`, VERIFIED, `CA_408_4_45_3.txt`, Murdo Connochie) | **390** | **-18 rows** | `e10f14a2f3d4171c7f84393d10621f8834622b3de4d86338d2855fe2ab35c953` |
| `CA_423_4_46_3.txt` | `432` (`k=46`, VERIFIED, `CA_432_4_46_3.txt`, Murdo Connochie) | **423** | **-9 rows** | `90a3ea85b40dc9b197fb523301c457d054a70f4954d1fd3aa76a13de68950950` |
| `CA_438_4_47_3.txt` | `441` (`k=49`, VERIFIED, `CA_441_4_49_3.txt`, Craig Vander Galien) | **438** | **-3 rows** | `831ab9502bb3346bd6dbdf37864a40e17804b79c48f70693fde935641226aeed` |
| `CA_441_4_50_3.txt` | `444` (`k=50`, VERIFIED, `CA_444_4_50_3.txt`, Craig Vander Galien) | **441** | **-3 rows** | `b730759b06b9fc8ad521ecbcfd68ee557713d65a5b0615e2ba1e6d435cf87c00` |
| `CA_444_4_51_3.txt` | `461` (`k=51`, VERIFIED, `CA_461_4_51_3.txt`, Murdo Connochie) | **444** | **-17 rows** | `8a61a7f454bb6fd98b9f38a22eb9e56dc6cb4061ffd8c1ac0f74f6876b791451` |
| `CA_463_4_52_3.txt` | `479` (`k=52`, VERIFIED, `CA_479_4_52_3.txt`, Murdo Connochie) | **463** | **-16 rows** | `8e9a89f5d245c1eb42e56ff38d1bc8fcd0e32976a1716c2aa1eeba2c56a27e18` |
| `CA_480_4_53_3.txt` | `489` (`k=53`, VERIFIED, `CA_489_4_53_3.txt`, Murdo Connochie) | **480** | **-9 rows** | `6ad33a089c097172dc02e313f19b1a94b94208a9c300cab052f6737b17fa2b50` |
| `CA_491_4_54_3.txt` | `494` (`k=54`, VERIFIED, `CA_494_4_54_3.txt`, Murdo Connochie) | **491** | **-3 rows** | `a4597293b2d9e10043252053a5624d3285420fb589e5f6a664f711d1182e74c7` |

## Construction:

Every array was constructed by combining two stages (with chained column extensions where noted):

1. **Ternary Strength-4 Column Extension (`extend`, `caex-tjaa2021`):** Copy the verified `N0 x k0` base array into the top-left of an `N x (k0 + 1)` ternary matrix (including `N = N0` for zero-overhead extensions), greedily initialize the new column `k0` and any extra rows, keep the `N0 x k0` base submatrix frozen until convergence (up to `--freeze-steps` or stagnation), restore the best frozen matrix before unfreezing, and run a 4-thread portfolio racing to `0` uncovered 4-tuples across 50% breakout-weighted focused tabu (`tid % 2 == 1`), 25% unweighted Nurmela focused tabu (`tabu-n2004`, `tid % 4 == 0`), and 25% focused tabu with periodic simulated-annealing acceptance moves (`sa-cgmc2003`, `tid % 4 == 2`), all with best-basin anti-melt restoration.
2. **Iterative Row-Deletion Post-Optimization (`reduce` / `--auto-reduce`, `postop-nck2013`):** Compute each row's unique 4-tuple coverage loss, delete a lowest-loss row (diversified across worker threads via `tid + drop_offset`), and repair all uncovered 4-tuples using the same portfolio, repeating `N -> N - 1` until stalling.

## Built from:

All ten arrays descend from four verified, non-withdrawn cyclotomic group-orbit arrays in `table/arrays/`, each constructed by Craig Vander Galien (`vandergalien-vetted-a-2026-12`, entered 2026-12-08, `builds_on`: `group-ms2005;cyclotomy-c2010`):

1. **`table/arrays/CA_336_4_38_3.txt`** (SHA-256 `95cad20768edd0923c052feae9755360114a2cc577730e8d075e2559bcab9e30`) — root base for `CA_336_4_39_3.txt` (zero-overhead extension; 332 of 336 original rows unchanged on columns 0..37), chained to `CA_382_4_40_3.txt`.
2. **`table/arrays/CA_390_4_44_3.txt`** (SHA-256 `c06da10ac914045ee0de0cc4b26eb763f41aca8ef0c8bce8a859208b1b7d0234`) — root base for `CA_390_4_45_3.txt` (zero-overhead extension), chained to `CA_423_4_46_3.txt` and `CA_438_4_47_3.txt` (via intermediate `CA(425; 4, 46, 3)`).
3. **`table/arrays/CA_441_4_49_3.txt`** (SHA-256 `f2a3838a9d18db5a0491b6aedf97c9e5cd6e087839fc6b84940c1976518110d3`) — base for `CA_441_4_50_3.txt` (zero-overhead extension).
4. **`table/arrays/CA_444_4_50_3.txt`** (SHA-256 `e591a333f0f73284ebce8512ec98b7289c4e869627ce98b8748885122ee946ae`) — root base for `CA_444_4_51_3.txt` (zero-overhead extension), chained successively to `CA_463_4_52_3.txt`, `CA_480_4_53_3.txt`, and `CA_491_4_54_3.txt`.

## Program:

Both source files are included in this submission directory:

- `programs/ca_hunter_t4v3.cpp` — specialized strength-4 ternary (`t = 4`, `v = 3`, `k <= 64`) multi-threaded C++20 solver using 32-byte L2-resident `SubBits` zero/one coverage bitmasks per subset (81 tuples in two `uint64_t` words) and L1-resident two-bitplane row masks for 4-operation `d_H = 1` candidate lookup (`clang++ -O3 -mcpu=native -std=c++20 -pthread -o ca_hunter_t4v3 submissions/connochie-2026-12-t4v3-ext/programs/ca_hunter_t4v3.cpp`, or `g++ -O3 -march=native -std=c++20 -pthread ...` on x86_64/Linux).
- `programs/verify_indep.cpp` — independent brute-force verifier (`clang++ -O3 -std=c++20 -o verify_indep submissions/connochie-2026-12-t4v3-ext/programs/verify_indep.cpp`).

Runs were performed on an Apple M4 (4 performance cores used, 16 GB RAM, Apple Clang 21.0.0).

### Reproducibility Notes

- **Multi-threaded non-determinism:** Worker threads use deterministic per-thread seeds derived from `--seed`, but race independently on an atomic `stop_flag` under wall-clock limits (`--secs`, `--reduce-secs`). Re-running these commands will not necessarily reproduce byte-identical arrays across machines or thread schedules, though it reliably yields valid covering arrays of comparable sizes (and the zero-overhead extensions `CA_390_4_45_3`, `CA_441_4_50_3`, `CA_444_4_51_3` solve directly in 1–6 seconds).
- **Intermediate arrays:** `ca_hunter_t4v3` writes every intermediate size `N` to `--out` as `--auto-reduce` steps down `N -> N - 1`, so intermediate bases (`CA_425_4_46_3.txt`, `CA_439_4_47_3.txt`, `CA_493_4_54_3.txt`) are produced automatically by the preceding command in each chain.

### Commands, Seeds, and Settings

```bash
# t=4, v=3, k=39..40 chain from table/arrays/CA_336_4_38_3.txt
./ca_hunter_t4v3 extend --k 39 --n 364 --base table/arrays/CA_336_4_38_3.txt --threads 4 --secs 90 --reduce-secs 75 --freeze-steps 80000 --seed 39364 --auto-reduce --out out  # -> CA_336_4_39_3.txt
./ca_hunter_t4v3 extend --k 40 --n 383 --base out/CA_336_4_39_3.txt --threads 4 --secs 90 --reduce-secs 45 --freeze-steps 80000 --seed 40383 --auto-reduce --out out           # -> CA_382_4_40_3.txt

# t=4, v=3, k=45..47 chain from table/arrays/CA_390_4_44_3.txt
./ca_hunter_t4v3 extend --k 45 --n 390 --base table/arrays/CA_390_4_44_3.txt --threads 4 --secs 25 --freeze-steps 50000 --seed 45390 --out out                                 # -> CA_390_4_45_3.txt
./ca_hunter_t4v3 extend --k 46 --n 431 --base out/CA_390_4_45_3.txt --threads 4 --secs 60 --reduce-secs 45 --freeze-steps 80000 --seed 46431 --auto-reduce --out out           # -> CA_425_4_46_3.txt
./ca_hunter_t4v3 reduce --k 46 --base out/CA_425_4_46_3.txt --threads 4 --reduce-secs 60 --seed 46999 --drop-offset 4 --out out                                                # -> CA_423_4_46_3.txt
./ca_hunter_t4v3 extend --k 47 --n 440 --base out/CA_425_4_46_3.txt --threads 4 --secs 75 --reduce-secs 45 --freeze-steps 80000 --seed 47440 --auto-reduce --out out           # -> CA_439_4_47_3.txt
./ca_hunter_t4v3 reduce --k 47 --base out/CA_439_4_47_3.txt --threads 4 --reduce-secs 60 --seed 47999 --drop-offset 4 --out out                                                # -> CA_438_4_47_3.txt

# t=4, v=3, k=50 from table/arrays/CA_441_4_49_3.txt
./ca_hunter_t4v3 extend --k 50 --n 441 --base table/arrays/CA_441_4_49_3.txt --threads 4 --secs 25 --freeze-steps 50000 --seed 50441 --out out                                 # -> CA_441_4_50_3.txt

# t=4, v=3, k=51..54 chain from table/arrays/CA_444_4_50_3.txt
./ca_hunter_t4v3 extend --k 51 --n 444 --base table/arrays/CA_444_4_50_3.txt --threads 4 --secs 25 --freeze-steps 50000 --seed 51444 --out out                                 # -> CA_444_4_51_3.txt
./ca_hunter_t4v3 extend --k 52 --n 478 --base out/CA_444_4_51_3.txt --threads 4 --secs 60 --reduce-secs 40 --freeze-steps 80000 --seed 52478 --auto-reduce --out out           # -> CA_463_4_52_3.txt
./ca_hunter_t4v3 extend --k 53 --n 488 --base out/CA_463_4_52_3.txt --threads 4 --secs 60 --reduce-secs 40 --freeze-steps 80000 --seed 53488 --auto-reduce --out out           # -> CA_480_4_53_3.txt
./ca_hunter_t4v3 extend --k 54 --n 493 --base out/CA_480_4_53_3.txt --threads 4 --secs 60 --reduce-secs 40 --freeze-steps 80000 --seed 54493 --auto-reduce --out out           # -> CA_493_4_54_3.txt
./ca_hunter_t4v3 reduce --k 54 --base out/CA_493_4_54_3.txt --threads 4 --reduce-secs 60 --seed 54999 --drop-offset 4 --out out                                                # -> CA_491_4_54_3.txt
```

### Exact Verification

All 10 arrays were checked exhaustively across all `C(k, 4)` column 4-sets and all `3^4 = 81` ternary 4-tuples using `ca_verify.c`, `programs/verify_indep.cpp`, and `python3 tools/check_submission.py submissions/connochie-2026-12-t4v3-ext`.
