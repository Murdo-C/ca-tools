# connochie-2026-12-t7-binary: Six strength-7 binary covering arrays below the table

Author: Murdo Connochie (ORCID 0009-0003-7793-8216)
AI tools used: yes

## Summary of New Records (Baseline: `chrispbsmolen/ca-tools@main`, commit `875c226`, 2026-12-13)

| Array | Previous Table Best (`ca_frame.csv`) | New Size `N` | Improvement | SHA-256 |
| --- | --- | --- | --- | --- |
| `CA_677_7_20_2.txt` | `680` (`k=20`, VERIFIED, `CA_680_7_20_2.txt`, Bai XunDi) | **677** | **-3 rows** | `acb233ffc2568a4adc04fbfc4e11aa62376d82af8997401b8caa3505e8e47283` |
| `CA_780_7_22_2.txt` | `792` (`k=22`, VERIFIED, `CA_792_7_22_2.txt`, Bai XunDi) | **780** | **-12 rows** | `3d677493ae445ab1553905e7e98e6b35e4dd8751616d1c5f83b1c7d7162e07e7` |
| `CA_821_7_23_2.txt` | `828` (`k=23`, VERIFIED, `CA_828_7_23_2.txt`, Bai XunDi) | **821** | **-7 rows** | `80670ae9a6cd689fe7b73465d3c6dc066d90c39d98bdddd41b62ddc8ae68fdfb` |
| `CA_861_7_24_2.txt` | `864` (`k=24`, VERIFIED, `CA_864_7_24_2.txt`, Bai XunDi) | **861** | **-3 rows** | `c86010fa8f4175417336a21355434b005d52c21eca092534f6e4766be9307727` |
| `CA_895_7_25_2.txt` | `900` (`k=25`, VERIFIED, `CA_900_7_25_2.txt`, Bai XunDi) | **895** | **-5 rows** | `dcebd07d3529c92705495ae2a5e48fda7645c92141ff7ce06de48d386ac35b63` |
| `CA_928_7_26_2.txt` | `934` (`k=32`, VERIFIED, `CA_934_7_32_2.txt`, Yiming Tao) | **928** | **-6 rows** | `8ca440cda02ac67527d15eb44e888a82ef0c90125079c0ae57b70bdbb67d18ac` |

## Construction:

Every array was constructed by combining two stages (with chained column extensions for `k=22..26`):

1. **Binary Column Extension (`extend`, `caex-tjaa2021`):** Copy the verified `N0 x k0` base array into the top-left of an `N x (k0 + 1)` binary matrix, greedily initialize the new column `k0` on rows `0..N0-1` and extra rows `N0..N-1` (with half the worker threads planting uncovered 7-tuples into extra rows and greedily filling remaining coordinates), keep the `N0 x k0` base submatrix frozen until convergence (up to `--freeze-steps` or stagnation), restore the best frozen matrix before unfreezing, and run a multi-threaded portfolio where independent worker threads race to `0` uncovered 7-tuples across three strategies: 50% breakout-weighted focused tabu (`tid % 2 == 1`), 25% unweighted Nurmela focused tabu (`tabu-n2004`, `tid % 4 == 0`), and 25% focused tabu with periodic simulated-annealing acceptance moves (`sa-cgmc2003`, `tid % 4 == 2`), all with best-basin anti-melt restoration.
2. **Iterative Row-Deletion Post-Optimization (`reduce` / `--auto-reduce`, `postop-nck2013`):** Compute each row's unique 7-tuple coverage loss, delete a lowest-loss row (diversified across worker threads via `tid + drop_offset`), and repair all uncovered 7-tuples using the same portfolio, repeating `N -> N - 1` until stalling.

## Built from:

All six arrays descend from two verified, non-withdrawn arrays in `table/arrays/`:

1. **`table/arrays/CA_580_7_19_2.txt`** (`vandergalien-tabu-reductions-2026-12`, entered 2026-12-09, credit Craig Vander Galien — reduced from Christopher Smolen's `table/arrays/CA_592_7_19_2.txt` in `smolen-2026-12-t7-signed-orbit`, `builds_on`: `postop-nck2013;tabu-n2004;group-ms2005`, SHA-256 `635803d608a66e616b900accec78f1be3fa8e1e3b2fa928175bcc90ae8e13570`) — base for `CA_677_7_20_2.txt`.
2. **`table/arrays/CA_714_7_21_2.txt`** (`bai-xundi-2026-12-cyclic`, entered 2026-12-08, credit Bai XunDi, `builds_on`: `group-ms2005;sa-cgmc2003`, SHA-256 `50ef86719ff2d9e69bbaeae3c06f1584aa8444d6a7a3f0d211ffddbfde936843`) — root base for `CA_780_7_22_2.txt`, chained successively to `CA_821_7_23_2.txt` (via intermediate `CA(782; 7, 22, 2)`), `CA_861_7_24_2.txt` (via intermediate `CA(822; 7, 23, 2)`), `CA_895_7_25_2.txt` (from sibling `CA_861_7_24_2.txt`), and `CA_928_7_26_2.txt` (via intermediate `CA(896; 7, 25, 2)`).

## Program:

Both source files are included in this submission directory:

- `programs/ca_hunter_bin.cpp` — binary-specialized (`v = 2`, `t <= 7`, `k <= 32`) multi-threaded C++20 solver using 32-byte L2-resident `SubBits` zero/one coverage bitmasks per subset and L1-resident `uint32_t` row bitsets (`clang++ -O3 -mcpu=native -std=c++20 -pthread -o ca_hunter_bin submissions/connochie-2026-12-t7-binary/programs/ca_hunter_bin.cpp`, or `g++ -O3 -march=native -std=c++20 -pthread ...` on x86_64/Linux).
- `programs/verify_indep.cpp` — independent brute-force verifier (`clang++ -O3 -std=c++20 -o verify_indep submissions/connochie-2026-12-t7-binary/programs/verify_indep.cpp`).

Runs were performed on an Apple M4 (4 performance cores used, 16 GB RAM, Apple Clang 21.0.0).

### Reproducibility Notes

- **Multi-threaded non-determinism:** Worker threads use deterministic per-thread seeds derived from `--seed`, but race independently on an atomic `stop_flag` under wall-clock limits (`--secs`, `--reduce-secs`). Re-running these commands will not necessarily reproduce byte-identical arrays across machines or thread schedules, though it reliably yields valid covering arrays of comparable sizes.
- **Intermediate arrays:** `ca_hunter_bin` writes every intermediate size `N` to `--out` as `--auto-reduce` steps down `N -> N - 1`, so intermediate bases (`CA_678_7_20_2.txt`, `CA_782_7_22_2.txt`, `CA_822_7_23_2.txt`, `CA_896_7_25_2.txt`, `CA_933_7_26_2.txt`) are generated directly by the preceding command in each chain.
- **Solver revision note:** The `--drop-offset` CLI flag (default `0`, preserving prior behavior identically) was added to `programs/ca_hunter_bin.cpp` immediately before the final polish `reduce` runs (`--seed 720555..726555`) so polish passes could test distinct candidate rows for deletion.

### Commands, Seeds, and Settings

```bash
# t=7, v=2, k=20 from table/arrays/CA_580_7_19_2.txt
./ca_hunter_bin extend --t 7 --k 20 --n 679 --base table/arrays/CA_580_7_19_2.txt --threads 4 --secs 120 --reduce-secs 45 --freeze-steps 4500 --seed 72099 --auto-reduce --out out   # -> CA_678_7_20_2.txt
./ca_hunter_bin reduce --t 7 --k 20 --base out/CA_678_7_20_2.txt --threads 4 --reduce-secs 110 --seed 720555 --drop-offset 4 --out out                                           # -> CA_677_7_20_2.txt

# t=7, v=2, k=22..26 chain from table/arrays/CA_714_7_21_2.txt
./ca_hunter_bin extend --t 7 --k 22 --n 791 --base table/arrays/CA_714_7_21_2.txt --threads 4 --secs 150 --reduce-secs 50 --freeze-steps 2000 --seed 72201 --auto-reduce --out out  # -> CA_782_7_22_2.txt
./ca_hunter_bin reduce --t 7 --k 22 --base out/CA_782_7_22_2.txt --threads 4 --reduce-secs 100 --seed 722555 --drop-offset 4 --out out                                              # -> CA_780_7_22_2.txt
./ca_hunter_bin extend --t 7 --k 23 --n 827 --base out/CA_782_7_22_2.txt --threads 4 --secs 150 --reduce-secs 50 --freeze-steps 2000 --seed 72301 --auto-reduce --out out           # -> CA_822_7_23_2.txt
./ca_hunter_bin reduce --t 7 --k 23 --base out/CA_822_7_23_2.txt --threads 4 --reduce-secs 100 --seed 723555 --drop-offset 4 --out out                                              # -> CA_821_7_23_2.txt
./ca_hunter_bin extend --t 7 --k 24 --n 863 --base out/CA_822_7_23_2.txt --threads 4 --secs 150 --reduce-secs 60 --freeze-steps 2000 --seed 72401 --auto-reduce --out out           # -> CA_861_7_24_2.txt
./ca_hunter_bin extend --t 7 --k 25 --n 899 --base out/CA_861_7_24_2.txt --threads 4 --secs 180 --reduce-secs 60 --freeze-steps 2000 --seed 72501 --auto-reduce --out out           # -> CA_896_7_25_2.txt
./ca_hunter_bin reduce --t 7 --k 25 --base out/CA_896_7_25_2.txt --threads 4 --reduce-secs 120 --seed 725555 --drop-offset 4 --out out                                              # -> CA_895_7_25_2.txt
./ca_hunter_bin extend --t 7 --k 26 --n 933 --base out/CA_896_7_25_2.txt --threads 3 --secs 180 --reduce-secs 60 --freeze-steps 2000 --seed 72601 --auto-reduce --out out           # -> CA_933_7_26_2.txt
./ca_hunter_bin reduce --t 7 --k 26 --base out/CA_933_7_26_2.txt --threads 3 --reduce-secs 120 --seed 726555 --drop-offset 0 --out out                                              # -> CA_928_7_26_2.txt
```

### Exact Verification

All 6 arrays were checked exhaustively across all `C(k, 7)` column 7-sets and all `2^7 = 128` binary 7-tuples using `ca_verify.c`, `programs/verify_indep.cpp`, and `python3 tools/check_submission.py submissions/connochie-2026-12-t7-binary`.
