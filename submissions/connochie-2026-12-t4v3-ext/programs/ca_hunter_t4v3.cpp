// High-speed Ternary Strength-4 (t=4, v=3, k <= 64) Multi-threaded Covering Array Hunter
// Specialized data layout for Apple Silicon / modern CPUs:
//  - 32-byte alignas(32) SubBits (81-bit zero_mask + 81-bit one_mask per subset): 2.6 MB at k=39 (L2-resident)
//  - L1-resident 2-bitplane rows (uint64_t b0[N], b1[N]) for 4-op d_H=1 candidate lookup (zero subset_tuples)
//  - uint8_t row_tuples and uint8_t cov (with overflow guard) for compact memory footprint
//  - Packed uint32_t col_cs = (s << 2) | pos (33 KB per column at k=39, L1-resident)
//  - Portfolio of Nurmela focused tabu, breakout-weighted focused tabu, and focused tabu + SA
//  - Built-in exact independent verification before accepting any 0-uncovered solution

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <mutex>
#include <numeric>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;

static constexpr uint32_t VT = 81;

struct alignas(32) SubBits {
    uint64_t z[2];  // bit u in [0..80] is 1 iff cov[u] == 0
    uint64_t o[2];  // bit u in [0..80] is 1 iff cov[u] == 1
};

struct Problem {
    int k = 0;
    uint32_t M = 0;
    uint32_t T_total = 0;
    std::vector<std::array<uint8_t, 4>> subset_cols;
    std::vector<uint64_t> subset_mask;
    std::vector<std::vector<uint32_t>> col_cs;  // (s << 2) | pos

    void init(int k_) {
        k = k_;
        subset_cols.clear();
        subset_mask.clear();
        col_cs.assign(k, {});

        for (int c0 = 0; c0 < k; ++c0)
        for (int c1 = c0 + 1; c1 < k; ++c1)
        for (int c2 = c1 + 1; c2 < k; ++c2)
        for (int c3 = c2 + 1; c3 < k; ++c3) {
            uint32_t s = static_cast<uint32_t>(subset_cols.size());
            subset_cols.push_back({static_cast<uint8_t>(c0), static_cast<uint8_t>(c1),
                                   static_cast<uint8_t>(c2), static_cast<uint8_t>(c3)});
            subset_mask.push_back((1ULL << c0) | (1ULL << c1) | (1ULL << c2) | (1ULL << c3));
            col_cs[c0].push_back((s << 2) | 0u);
            col_cs[c1].push_back((s << 2) | 1u);
            col_cs[c2].push_back((s << 2) | 2u);
            col_cs[c3].push_back((s << 2) | 3u);
        }
        M = static_cast<uint32_t>(subset_cols.size());
        T_total = M * VT;
    }
};

static bool load_array(const std::string& path, std::vector<uint8_t>& A, int& N_out, int& k_out) {
    std::ifstream in(path);
    if (!in) return false;
    std::vector<std::vector<int>> rows;
    std::string line;
    int min_v = 1000000, max_v = -1000000;
    while (std::getline(in, line)) {
        for (char& ch : line) if (ch == ',' || ch == ';') ch = ' ';
        std::istringstream iss(line);
        std::string tok;
        std::vector<int> r;
        while (iss >> tok) {
            int val = std::stoi(tok);
            r.push_back(val);
            min_v = std::min(min_v, val);
            max_v = std::max(max_v, val);
        }
        if (!r.empty()) rows.push_back(std::move(r));
    }
    if (rows.empty()) return false;
    N_out = static_cast<int>(rows.size());
    k_out = static_cast<int>(rows[0].size());
    if (k_out > 64) return false;
    int shift = (min_v == 1 && max_v == 3) ? 1 : 0;
    A.resize(static_cast<size_t>(N_out) * k_out);
    for (int r = 0; r < N_out; ++r) {
        if (static_cast<int>(rows[r].size()) != k_out) return false;
        for (int c = 0; c < k_out; ++c) {
            int x = rows[r][c] - shift;
            if (x < 0 || x > 2) return false;
            A[static_cast<size_t>(r) * k_out + c] = static_cast<uint8_t>(x);
        }
    }
    return true;
}

static void save_array(const std::string& path, const std::vector<uint8_t>& A, int N, int k) {
    std::ofstream out(path);
    for (int r = 0; r < N; ++r) {
        for (int c = 0; c < k; ++c) {
            if (c) out << ' ';
            out << static_cast<int>(A[static_cast<size_t>(r) * k + c]);
        }
        out << '\n';
    }
}

static uint64_t independent_uncov_count(const Problem& prob, const std::vector<uint8_t>& A, int N) {
    uint64_t uncov = 0;
    const int k = prob.k;
    for (uint32_t s = 0; s < prob.M; ++s) {
        const auto& c = prob.subset_cols[s];
        uint64_t s0 = 0, s1 = 0;
        for (int r = 0; r < N; ++r) {
            const uint8_t* row = &A[static_cast<size_t>(r) * k];
            uint32_t code = static_cast<uint32_t>(row[c[0]]) * 27u
                          + static_cast<uint32_t>(row[c[1]]) * 9u
                          + static_cast<uint32_t>(row[c[2]]) * 3u
                          + static_cast<uint32_t>(row[c[3]]);
            if (code < 64u) s0 |= (1ULL << code);
            else s1 |= (1ULL << (code - 64u));
        }
        uint64_t m0 = ~s0;
        uint64_t m1 = ((1ULL << 17) - 1ULL) & ~s1;
        uncov += static_cast<uint64_t>(__builtin_popcountll(m0) + __builtin_popcountll(m1));
    }
    return uncov;
}

static std::vector<uint32_t> compute_unique_row_losses(const Problem& prob, const std::vector<uint8_t>& A, int N) {
    std::vector<uint32_t> losses(N, 0);
    std::array<uint16_t, VT> cnt{};
    std::array<int32_t, VT> owner{};
    const int k = prob.k;
    for (uint32_t s = 0; s < prob.M; ++s) {
        cnt.fill(0);
        const auto& c = prob.subset_cols[s];
        for (int r = 0; r < N; ++r) {
            const uint8_t* row = &A[static_cast<size_t>(r) * k];
            uint32_t code = static_cast<uint32_t>(row[c[0]]) * 27u
                          + static_cast<uint32_t>(row[c[1]]) * 9u
                          + static_cast<uint32_t>(row[c[2]]) * 3u
                          + static_cast<uint32_t>(row[c[3]]);
            if (cnt[code] == 0) owner[code] = r;
            cnt[code]++;
        }
        for (uint32_t u = 0; u < VT; ++u) {
            if (cnt[u] == 1) losses[owner[u]]++;
        }
    }
    return losses;
}

struct SolverState {
    const Problem& prob;
    int N;
    std::vector<uint8_t> A;
    std::vector<uint64_t> b0;
    std::vector<uint64_t> b1;
    std::vector<uint64_t> frozen_mask;
    std::vector<uint8_t> cov;
    std::vector<SubBits> sub_bits;
    std::vector<uint16_t> weight;
    std::vector<uint32_t> uncov_list;
    std::vector<int32_t> uncov_pos;
    std::vector<uint8_t> row_tuples;
    std::vector<uint64_t> tabu_until;
    bool cov_overflow = false;

    SolverState(const Problem& p, int n, bool need_weights)
        : prob(p), N(n),
          A(static_cast<size_t>(n) * p.k, 0),
          b0(n, 0),
          b1(n, 0),
          frozen_mask(n, 0),
          cov(p.T_total, 0),
          sub_bits(p.M),
          weight(need_weights ? p.T_total : 0, 1),
          uncov_pos(p.T_total, -1),
          row_tuples(static_cast<size_t>(n) * p.M, 0),
          tabu_until(static_cast<size_t>(n) * p.k * 3, 0) {}

    void sync_bitplanes() {
        const int k = prob.k;
        for (int r = 0; r < N; ++r) {
            uint64_t p0 = 0, p1 = 0;
            const uint8_t* row = &A[static_cast<size_t>(r) * k];
            for (int c = 0; c < k; ++c) {
                uint8_t x = row[c];
                if (x & 1u) p0 |= (1ULL << c);
                if (x & 2u) p1 |= (1ULL << c);
            }
            b0[r] = p0;
            b1[r] = p1;
        }
    }

    void rebuild_tables() {
        sync_bitplanes();
        std::fill(cov.begin(), cov.end(), 0);
        std::fill(uncov_pos.begin(), uncov_pos.end(), -1);
        uncov_list.clear();
        cov_overflow = false;

        const uint32_t M = prob.M;
        const int k = prob.k;
        for (int r = 0; r < N; ++r) {
            const uint8_t* row = &A[static_cast<size_t>(r) * k];
            uint8_t* rt = &row_tuples[static_cast<size_t>(r) * M];
            for (uint32_t s = 0; s < M; ++s) {
                const auto& c = prob.subset_cols[s];
                uint32_t code = static_cast<uint32_t>(row[c[0]]) * 27u
                              + static_cast<uint32_t>(row[c[1]]) * 9u
                              + static_cast<uint32_t>(row[c[2]]) * 3u
                              + static_cast<uint32_t>(row[c[3]]);
                rt[s] = static_cast<uint8_t>(code);
                uint32_t u = s * VT + code;
                if (cov[u] < 255) cov[u]++;
                else cov_overflow = true;
            }
        }
        for (uint32_t s = 0; s < M; ++s) {
            SubBits sb{{0, 0}, {0, 0}};
            const uint32_t base = s * VT;
            for (uint32_t code = 0; code < VT; ++code) {
                uint8_t cv = cov[base + code];
                if (cv == 0) {
                    sb.z[code >> 6] |= (1ULL << (code & 63));
                    uint32_t u = base + code;
                    uncov_pos[u] = static_cast<int32_t>(uncov_list.size());
                    uncov_list.push_back(u);
                } else if (cv == 1) {
                    sb.o[code >> 6] |= (1ULL << (code & 63));
                }
            }
            sub_bits[s] = sb;
        }
    }

    inline int32_t eval_move_unweighted(int r, int c, int new_sym) const {
        const int old_sym = A[static_cast<size_t>(r) * prob.k + c];
        const int diff = new_sym - old_sym;
        const int dstride[4] = {diff * 27, diff * 9, diff * 3, diff};
        const uint8_t* __restrict rt = &row_tuples[static_cast<size_t>(r) * prob.M];
        const SubBits* __restrict sb_arr = sub_bits.data();
        const uint32_t* __restrict cs = prob.col_cs[c].data();
        const size_t len = prob.col_cs[c].size();
        int32_t d_uncov = 0;
        for (size_t i = 0; i < len; ++i) {
            uint32_t e = cs[i];
            uint32_t s = e >> 2;
            uint8_t oc = rt[s];
            uint8_t nc = static_cast<uint8_t>(static_cast<int>(oc) + dstride[e & 3u]);
            const SubBits& sb = sb_arr[s];
            d_uncov += static_cast<int32_t>((sb.o[oc >> 6] >> (oc & 63)) & 1ULL);
            d_uncov -= static_cast<int32_t>((sb.z[nc >> 6] >> (nc & 63)) & 1ULL);
        }
        return d_uncov;
    }

    inline std::pair<int32_t, int64_t> eval_move_weighted(int r, int c, int new_sym) const {
        const int old_sym = A[static_cast<size_t>(r) * prob.k + c];
        const int diff = new_sym - old_sym;
        const int dstride[4] = {diff * 27, diff * 9, diff * 3, diff};
        const uint8_t* __restrict rt = &row_tuples[static_cast<size_t>(r) * prob.M];
        const SubBits* __restrict sb_arr = sub_bits.data();
        const uint16_t* __restrict wt = weight.data();
        const uint32_t* __restrict cs = prob.col_cs[c].data();
        const size_t len = prob.col_cs[c].size();
        int32_t d_uncov = 0;
        int64_t d_w = 0;
        for (size_t i = 0; i < len; ++i) {
            uint32_t e = cs[i];
            uint32_t s = e >> 2;
            uint8_t oc = rt[s];
            uint8_t nc = static_cast<uint8_t>(static_cast<int>(oc) + dstride[e & 3u]);
            const SubBits& sb = sb_arr[s];
            if ((sb.o[oc >> 6] >> (oc & 63)) & 1ULL) {
                d_uncov += 1;
                d_w += static_cast<int64_t>(wt[s * VT + oc]);
            }
            if ((sb.z[nc >> 6] >> (nc & 63)) & 1ULL) {
                d_uncov -= 1;
                d_w -= static_cast<int64_t>(wt[s * VT + nc]);
            }
        }
        return {d_uncov, d_w};
    }

    inline void apply_move(int r, int c, int new_sym) {
        size_t idx = static_cast<size_t>(r) * prob.k + c;
        int old_sym = A[idx];
        if (old_sym == new_sym) return;
        A[idx] = static_cast<uint8_t>(new_sym);
        uint64_t bit = 1ULL << c;
        if (new_sym & 1) b0[r] |= bit; else b0[r] &= ~bit;
        if (new_sym & 2) b1[r] |= bit; else b1[r] &= ~bit;

        const int diff = new_sym - old_sym;
        const int dstride[4] = {diff * 27, diff * 9, diff * 3, diff};
        uint8_t* __restrict rt = &row_tuples[static_cast<size_t>(r) * prob.M];
        SubBits* __restrict sb_arr = sub_bits.data();
        uint8_t* __restrict cv = cov.data();
        const uint32_t* __restrict cs = prob.col_cs[c].data();
        const size_t len = prob.col_cs[c].size();

        for (size_t i = 0; i < len; ++i) {
            uint32_t e = cs[i];
            uint32_t s = e >> 2;
            uint8_t oc = rt[s];
            uint8_t nc = static_cast<uint8_t>(static_cast<int>(oc) + dstride[e & 3u]);
            rt[s] = nc;

            uint32_t base = s * VT;
            uint32_t old_u = base + oc;
            uint32_t new_u = base + nc;
            SubBits& sb = sb_arr[s];

            uint8_t prev_old = cv[old_u];
            if (prev_old < 255) {
                uint8_t after_old = prev_old - 1;
                cv[old_u] = after_old;
                if (after_old == 0) {
                    sb.o[oc >> 6] &= ~(1ULL << (oc & 63));
                    sb.z[oc >> 6] |= (1ULL << (oc & 63));
                    uncov_pos[old_u] = static_cast<int32_t>(uncov_list.size());
                    uncov_list.push_back(old_u);
                } else if (after_old == 1) {
                    sb.o[oc >> 6] |= (1ULL << (oc & 63));
                }
            }

            uint8_t prev_new = cv[new_u];
            if (prev_new < 255) {
                uint8_t after_new = prev_new + 1;
                cv[new_u] = after_new;
                if (prev_new == 0) {
                    sb.z[nc >> 6] &= ~(1ULL << (nc & 63));
                    sb.o[nc >> 6] |= (1ULL << (nc & 63));
                    int32_t pos = uncov_pos[new_u];
                    uint32_t last_u = uncov_list.back();
                    uncov_list[pos] = last_u;
                    uncov_pos[last_u] = pos;
                    uncov_list.pop_back();
                    uncov_pos[new_u] = -1;
                } else if (prev_new == 1) {
                    sb.o[nc >> 6] &= ~(1ULL << (nc & 63));
                }
            } else {
                cov_overflow = true;
            }
        }
    }
};

struct CandMove {
    int r;
    int c;
    int sym;
};

struct SearchResult {
    bool solved = false;
    uint32_t best_uncov = std::numeric_limits<uint32_t>::max();
    std::vector<uint8_t> best_A;
    uint64_t total_steps = 0;
    double elapsed_sec = 0.0;
};

static SearchResult run_parallel_search(
    const Problem& prob, int N, int mode_type,
    const std::vector<uint8_t>* base_A, int base_N, int base_k,
    int threads, double max_secs, uint64_t freeze_steps, bool keep_frozen,
    uint64_t seed, bool verbose = false, int drop_offset = 0)
{
    std::atomic<bool> stop_flag{false};
    std::atomic<bool> solved_flag{false};
    std::atomic<uint32_t> global_best_uncov{std::numeric_limits<uint32_t>::max()};
    std::atomic<uint64_t> global_steps{0};
    std::mutex res_mtx;
    SearchResult final_res;

    std::vector<int> drop_candidates;
    if (mode_type == 2 && base_A != nullptr) {
        auto losses = compute_unique_row_losses(prob, *base_A, base_N);
        drop_candidates.resize(base_N);
        std::iota(drop_candidates.begin(), drop_candidates.end(), 0);
        std::sort(drop_candidates.begin(), drop_candidates.end(), [&](int a, int b) {
            return losses[a] < losses[b];
        });
        if (verbose) {
            std::cout << "  min_row_losses=[" << losses[drop_candidates[0]]
                      << "," << losses[drop_candidates[1]]
                      << "," << losses[drop_candidates[2]] << "]\n";
        }
    }

    auto t_start = std::chrono::steady_clock::now();
    std::vector<std::thread> pool;

    for (int tid = 0; tid < threads; ++tid) {
        pool.emplace_back([&, tid]() {
            std::mt19937_64 rng(seed ^ (0x9e3779b97f4a7c15ULL * (tid + 1)));
            // 0: Pure Nurmela Focused Tabu (25%)
            // 1: Breakout-Weighted Focused Tabu (50%)
            // 2: Focused Tabu + SA (25%)
            int strat = (tid % 2 == 1) ? 1 : ((tid % 4 == 2) ? 2 : 0);
            SolverState st(prob, N, strat == 1);

            bool freeze_active = false;
            uint64_t max_freeze = 0;
            if (mode_type == 1) {
                uint64_t base_mask = (base_k == 64) ? ~0ULL : ((1ULL << base_k) - 1ULL);
                for (int r = 0; r < base_N; ++r) {
                    for (int c = 0; c < base_k; ++c) {
                        st.A[static_cast<size_t>(r) * prob.k + c] = (*base_A)[static_cast<size_t>(r) * base_k + c];
                    }
                    for (int c = base_k; c < prob.k; ++c) {
                        st.A[static_cast<size_t>(r) * prob.k + c] = static_cast<uint8_t>(rng() % 3);
                    }
                    st.frozen_mask[r] = base_mask;
                }
                for (int r = base_N; r < N; ++r) {
                    for (int c = 0; c < prob.k; ++c) {
                        st.A[static_cast<size_t>(r) * prob.k + c] = static_cast<uint8_t>(rng() % 3);
                    }
                    st.frozen_mask[r] = 0;
                }
                st.rebuild_tables();

                // Greedy pass on new columns
                std::vector<int> row_order(base_N);
                std::iota(row_order.begin(), row_order.end(), 0);
                for (int pass = 0; pass < 3; ++pass) {
                    std::shuffle(row_order.begin(), row_order.end(), rng);
                    for (int r : row_order) {
                        for (int c = base_k; c < prob.k; ++c) {
                            int old_sym = st.A[static_cast<size_t>(r) * prob.k + c];
                            int best_sym = old_sym;
                            int32_t best_d = 0;
                            int tie = 1;
                            for (int sym = 0; sym < 3; ++sym) {
                                if (sym == old_sym) continue;
                                int32_t du = st.eval_move_unweighted(r, c, sym);
                                if (du < best_d) { best_d = du; best_sym = sym; tie = 1; }
                                else if (du == best_d && (rng() % (++tie) == 0)) best_sym = sym;
                            }
                            if (best_sym != old_sym) st.apply_move(r, c, best_sym);
                        }
                    }
                }
                // Greedy pass on extra rows
                std::vector<int> col_order(prob.k);
                std::iota(col_order.begin(), col_order.end(), 0);
                for (int r = base_N; r < N; ++r) {
                    uint64_t fixed_m = 0;
                    if ((tid % 2 == 0) && !st.uncov_list.empty()) {
                        uint32_t u = st.uncov_list[rng() % st.uncov_list.size()];
                        uint32_t s = u / VT;
                        uint32_t code = u % VT;
                        int tvals[4] = {
                            static_cast<int>(code / 27),
                            static_cast<int>((code / 9) % 3),
                            static_cast<int>((code / 3) % 3),
                            static_cast<int>(code % 3)
                        };
                        const auto& cols = prob.subset_cols[s];
                        for (int j = 0; j < 4; ++j) {
                            int c = cols[j];
                            fixed_m |= (1ULL << c);
                            if (st.A[static_cast<size_t>(r) * prob.k + c] != tvals[j]) {
                                st.apply_move(r, c, tvals[j]);
                            }
                        }
                    }
                    std::shuffle(col_order.begin(), col_order.end(), rng);
                    for (int c : col_order) {
                        if (fixed_m & (1ULL << c)) continue;
                        int old_sym = st.A[static_cast<size_t>(r) * prob.k + c];
                        int best_sym = old_sym;
                        int32_t best_d = 0;
                        int tie = 1;
                        for (int sym = 0; sym < 3; ++sym) {
                            if (sym == old_sym) continue;
                            int32_t du = st.eval_move_unweighted(r, c, sym);
                            if (du < best_d) { best_d = du; best_sym = sym; tie = 1; }
                            else if (du == best_d && (rng() % (++tie) == 0)) best_sym = sym;
                        }
                        if (best_sym != old_sym) st.apply_move(r, c, best_sym);
                    }
                }
                if (keep_frozen) {
                    max_freeze = std::numeric_limits<uint64_t>::max();
                    freeze_active = true;
                } else {
                    if (tid % 4 == 0) max_freeze = freeze_steps;
                    else if (tid % 4 == 1) max_freeze = freeze_steps / 2;
                    else if (tid % 4 == 2) max_freeze = freeze_steps * 2;
                    else max_freeze = std::min<uint64_t>(freeze_steps, 5000);
                    freeze_active = (max_freeze > 0);
                }
            } else if (mode_type == 2) {
                int pool_sz = std::min(base_N, std::max(4, threads + drop_offset));
                int pick_idx = (tid + drop_offset) % pool_sz;
                int drop_r = drop_candidates[pick_idx];
                int dst = 0;
                for (int r = 0; r < base_N; ++r) {
                    if (r == drop_r) continue;
                    std::copy_n(&(*base_A)[static_cast<size_t>(r) * prob.k], prob.k,
                                &st.A[static_cast<size_t>(dst) * prob.k]);
                    dst++;
                }
                st.rebuild_tables();
            }

            uint32_t thread_best = static_cast<uint32_t>(st.uncov_list.size());
            std::vector<uint8_t> thread_best_A = st.A;
            {
                std::lock_guard<std::mutex> lk(res_mtx);
                if (thread_best < final_res.best_uncov) {
                    final_res.best_uncov = thread_best;
                    final_res.best_A = st.A;
                    global_best_uncov.store(thread_best, std::memory_order_relaxed);
                }
            }
            if (thread_best == 0 && independent_uncov_count(prob, st.A, N) == 0) {
                std::lock_guard<std::mutex> lk(res_mtx);
                if (!solved_flag.exchange(true)) {
                    final_res.solved = true;
                    final_res.best_uncov = 0;
                    final_res.best_A = st.A;
                }
                stop_flag.store(true);
                return;
            }

            std::vector<CandMove> cands;
            cands.reserve(256);

            int frozen_tenure_min = std::max(5, std::min(22, (N * prob.k) / 300));
            int unfrozen_tenure_min = (tid % 2 == 0) ? 5 : std::max(6, std::min(22, (N * prob.k) / 260));
            int unfrozen_tenure_span = (tid % 2 == 0) ? 8 : std::max(6, unfrozen_tenure_min);

            uint64_t step = 0;
            uint64_t last_improve_step = 0;
            uint64_t freeze_patience = 12000;
            uint64_t restore_patience = 18000;
            double sa_temp = 0.45;

            auto collect_cands_for_tuple = [&](uint32_t u, bool use_freeze) {
                uint32_t s = u / VT;
                uint32_t code = u % VT;
                const auto& scols = prob.subset_cols[s];
                int tvals[4] = {
                    static_cast<int>(code / 27),
                    static_cast<int>((code / 9) % 3),
                    static_cast<int>((code / 3) % 3),
                    static_cast<int>(code % 3)
                };
                uint64_t mask = prob.subset_mask[s];
                uint64_t tb0 = 0, tb1 = 0;
                for (int j = 0; j < 4; ++j) {
                    if (tvals[j] & 1) tb0 |= (1ULL << scols[j]);
                    if (tvals[j] & 2) tb1 |= (1ULL << scols[j]);
                }
                cands.clear();
                const uint64_t* rb0 = st.b0.data();
                const uint64_t* rb1 = st.b1.data();
                if (!use_freeze) {
                    for (int r = 0; r < N; ++r) {
                        uint64_t diff = ((rb0[r] ^ tb0) | (rb1[r] ^ tb1)) & mask;
                        if (diff && (diff & (diff - 1ULL)) == 0ULL) {
                            int c = __builtin_ctzll(diff);
                            int sym = static_cast<int>(((tb0 >> c) & 1ULL) | (((tb1 >> c) & 1ULL) << 1));
                            cands.push_back({r, c, sym});
                        }
                    }
                } else {
                    const uint64_t* fm = st.frozen_mask.data();
                    for (int r = 0; r < N; ++r) {
                        uint64_t diff = ((rb0[r] ^ tb0) | (rb1[r] ^ tb1)) & mask;
                        if (diff && (diff & (diff - 1ULL)) == 0ULL && !(diff & fm[r])) {
                            int c = __builtin_ctzll(diff);
                            int sym = static_cast<int>(((tb0 >> c) & 1ULL) | (((tb1 >> c) & 1ULL) << 1));
                            cands.push_back({r, c, sym});
                        }
                    }
                }
                if (cands.empty()) {
                    int best_hd = 5;
                    for (int r = 0; r < N; ++r) {
                        uint64_t diff = ((rb0[r] ^ tb0) | (rb1[r] ^ tb1)) & mask;
                        uint64_t avail = use_freeze ? (diff & ~st.frozen_mask[r]) : diff;
                        if (!avail) continue;
                        int hd = __builtin_popcountll(diff);
                        if (hd <= best_hd) {
                            if (hd < best_hd) { best_hd = hd; cands.clear(); }
                            while (avail) {
                                int c = __builtin_ctzll(avail);
                                int sym = static_cast<int>(((tb0 >> c) & 1ULL) | (((tb1 >> c) & 1ULL) << 1));
                                cands.push_back({r, c, sym});
                                avail &= (avail - 1ULL);
                            }
                        }
                    }
                }
            };

            while (!stop_flag.load(std::memory_order_relaxed)) {
                if ((step & 63ULL) == 0) {
                    auto now = std::chrono::steady_clock::now();
                    double secs = std::chrono::duration<double>(now - t_start).count();
                    if (verbose && tid == 0 && (step % 16384ULL == 0) && step > 0) {
                        std::lock_guard<std::mutex> lk(res_mtx);
                        std::cout << "  [t=" << std::fixed << std::setprecision(1) << secs
                                  << "s tid0_step=" << step << " frz=" << freeze_active << "] cur=" << st.uncov_list.size()
                                  << " best=" << thread_best << " global=" << global_best_uncov.load() << "\n";
                    }
                    if (secs >= max_secs) {
                        stop_flag.store(true);
                        break;
                    }
                }

                if (freeze_active && !keep_frozen && (step >= max_freeze || (step - last_improve_step >= freeze_patience))) {
                    freeze_active = false;
                    st.A = thread_best_A;
                    st.rebuild_tables();
                    std::fill(st.tabu_until.begin(), st.tabu_until.end(), 0);
                    last_improve_step = step;
                }

                uint32_t cur_uncov = static_cast<uint32_t>(st.uncov_list.size());
                if (cur_uncov == 0) {
                    if (independent_uncov_count(prob, st.A, N) == 0) {
                        std::lock_guard<std::mutex> lk(res_mtx);
                        if (!solved_flag.exchange(true)) {
                            final_res.solved = true;
                            final_res.best_uncov = 0;
                            final_res.best_A = st.A;
                        }
                        stop_flag.store(true);
                        break;
                    } else {
                        st.rebuild_tables();
                        cur_uncov = static_cast<uint32_t>(st.uncov_list.size());
                    }
                }

                uint32_t melt_margin = std::max<uint32_t>(50, thread_best / 2 + 25);
                uint64_t cur_restore_pat = (thread_best <= 10) ? 3000 : restore_patience;
                if ((!freeze_active || keep_frozen) && ((cur_uncov > thread_best + melt_margin) || (step - last_improve_step >= cur_restore_pat))) {
                    st.A = thread_best_A;
                    st.rebuild_tables();
                    std::fill(st.tabu_until.begin(), st.tabu_until.end(), 0);
                    cur_uncov = static_cast<uint32_t>(st.uncov_list.size());
                    last_improve_step = step;
                    if (strat == 1) {
                        for (uint32_t uu : st.uncov_list) {
                            if (st.weight[uu] < 10000) st.weight[uu] += 1;
                        }
                    } else if (strat == 2) {
                        sa_temp = 0.55;
                    }
                    if (cur_uncov > 0) {
                        int kicks = (rng() % 3) + 1;
                        for (int q = 0; q < kicks; ++q) {
                            uint32_t uu = st.uncov_list[rng() % cur_uncov];
                            collect_cands_for_tuple(uu, freeze_active);
                            if (!cands.empty()) {
                                const auto& mv = cands[rng() % cands.size()];
                                st.apply_move(mv.r, mv.c, mv.sym);
                            }
                        }
                        cur_uncov = static_cast<uint32_t>(st.uncov_list.size());
                    }
                }

                uint32_t u = 0;
                if (strat == 1 && cur_uncov > 4 && (rng() % 3 == 0)) {
                    uint16_t bw = 0;
                    for (int q = 0; q < 4; ++q) {
                        uint32_t cu = st.uncov_list[rng() % cur_uncov];
                        if (st.weight[cu] >= bw) { bw = st.weight[cu]; u = cu; }
                    }
                } else {
                    u = st.uncov_list[rng() % cur_uncov];
                }

                collect_cands_for_tuple(u, freeze_active);
                if (cands.empty()) {
                    if (freeze_active && !keep_frozen) {
                        freeze_active = false;
                        collect_cands_for_tuple(u, false);
                    }
                    if (cands.empty()) { step++; continue; }
                }

                CandMove best_mv{-1, -1, -1};
                int32_t best_du = std::numeric_limits<int32_t>::max();
                int64_t best_score = std::numeric_limits<int64_t>::max();
                int tie_count = 0;

                CandMove fallback_mv{-1, -1, -1};
                int64_t fallback_score = std::numeric_limits<int64_t>::max();
                int32_t fallback_du = std::numeric_limits<int32_t>::max();
                int fallback_tie = 0;

                bool sa_accepted = false;
                if (strat == 2 && cands.size() > 1 && (rng() % 16 == 0)) {
                    const auto& mv = cands[rng() % cands.size()];
                    int32_t du = st.eval_move_unweighted(mv.r, mv.c, mv.sym);
                    if (du <= 0 || std::uniform_real_distribution<double>(0.0, 1.0)(rng) < std::exp(-static_cast<double>(du) / sa_temp)) {
                        best_mv = mv;
                        sa_accepted = true;
                    }
                }

                if (!sa_accepted) {
                    if (strat == 1) {
                        for (const auto& mv : cands) {
                            auto [du, dw] = st.eval_move_weighted(mv.r, mv.c, mv.sym);
                            int64_t new_uncov = static_cast<int64_t>(cur_uncov) + du;
                            if (new_uncov == 0) { best_mv = mv; break; }
                            bool is_tabu = st.tabu_until[(static_cast<size_t>(mv.r) * prob.k + mv.c) * 3 + mv.sym] > step;
                            bool aspired = (new_uncov < static_cast<int64_t>(thread_best));
                            if (!is_tabu || aspired) {
                                if (dw < best_score || (dw == best_score && du < best_du)) {
                                    best_score = dw; best_du = du; best_mv = mv; tie_count = 1;
                                } else if (dw == best_score && du == best_du && (rng() % (++tie_count) == 0)) {
                                    best_mv = mv;
                                }
                            }
                            if (dw < fallback_score || (dw == fallback_score && du < fallback_du)) {
                                fallback_score = dw; fallback_du = du; fallback_mv = mv; fallback_tie = 1;
                            } else if (dw == fallback_score && du == fallback_du && (rng() % (++fallback_tie) == 0)) {
                                fallback_mv = mv;
                            }
                        }
                    } else {
                        for (const auto& mv : cands) {
                            int32_t du = st.eval_move_unweighted(mv.r, mv.c, mv.sym);
                            int64_t new_uncov = static_cast<int64_t>(cur_uncov) + du;
                            if (new_uncov == 0) { best_mv = mv; break; }
                            bool is_tabu = st.tabu_until[(static_cast<size_t>(mv.r) * prob.k + mv.c) * 3 + mv.sym] > step;
                            bool aspired = (new_uncov < static_cast<int64_t>(thread_best));
                            if (!is_tabu || aspired) {
                                if (du < best_du) { best_du = du; best_mv = mv; tie_count = 1; }
                                else if (du == best_du && (rng() % (++tie_count) == 0)) best_mv = mv;
                            }
                            if (du < fallback_du) { fallback_du = du; fallback_mv = mv; fallback_tie = 1; }
                            else if (du == fallback_du && (rng() % (++fallback_tie) == 0)) fallback_mv = mv;
                        }
                    }
                    if (best_mv.r < 0) best_mv = fallback_mv;
                }

                if (best_mv.r >= 0) {
                    int old_sym = st.A[static_cast<size_t>(best_mv.r) * prob.k + best_mv.c];
                    st.apply_move(best_mv.r, best_mv.c, best_mv.sym);

                    uint64_t tenure = freeze_active
                        ? static_cast<uint64_t>(frozen_tenure_min + (rng() % std::max(4, frozen_tenure_min)))
                        : static_cast<uint64_t>(unfrozen_tenure_min + (rng() % unfrozen_tenure_span));
                    st.tabu_until[(static_cast<size_t>(best_mv.r) * prob.k + best_mv.c) * 3 + old_sym] = step + tenure;

                    uint32_t after_uncov = static_cast<uint32_t>(st.uncov_list.size());
                    if (after_uncov < thread_best) {
                        thread_best = after_uncov;
                        thread_best_A = st.A;
                        last_improve_step = step;
                        if (after_uncov < global_best_uncov.load(std::memory_order_relaxed)) {
                            std::lock_guard<std::mutex> lk(res_mtx);
                            if (after_uncov < final_res.best_uncov) {
                                final_res.best_uncov = after_uncov;
                                final_res.best_A = st.A;
                                global_best_uncov.store(after_uncov, std::memory_order_relaxed);
                            }
                        }
                    }
                }

                uint64_t bump_interval = (thread_best <= 15) ? 200 : 1200;
                if (strat == 1 && ((step - last_improve_step) % bump_interval == bump_interval - 1)) {
                    for (uint32_t uu : st.uncov_list) {
                        if (st.weight[uu] < 10000) st.weight[uu] += 1;
                    }
                }
                if (strat == 2) sa_temp = std::max(0.05, sa_temp * 0.9999);
                step++;
            }
            global_steps.fetch_add(step, std::memory_order_relaxed);
        });
    }

    for (auto& th : pool) th.join();
    auto t_end = std::chrono::steady_clock::now();
    final_res.elapsed_sec = std::chrono::duration<double>(t_end - t_start).count();
    final_res.total_steps = global_steps.load();
    return final_res;
}

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "Usage: ca_hunter_t4v3 <extend|reduce> --k K [--n N] --base FILE "
                     "[--threads 4] [--secs 120] [--reduce-secs 90] [--freeze-steps 200000] "
                     "[--keep-frozen] [--drop-offset 0] [--seed 42] [--auto-reduce] [--verbose] [--out DIR]\n";
        return 2;
    }
    std::string mode = argv[1];
    int k = 0, N = 0;
    std::string base_path, out_dir = ".";
    int threads = 4;
    double secs = 120.0;
    double reduce_secs = 90.0;
    uint64_t freeze_steps = 200000;
    bool keep_frozen = false;
    uint64_t seed = 20261213;
    bool auto_reduce = false;
    bool verbose = false;
    int drop_offset = 0;

    for (int i = 2; i < argc; ++i) {
        std::string arg = argv[i];
        auto need = [&](const std::string& name) -> std::string {
            if (i + 1 >= argc) { std::cerr << "Missing value for " << name << "\n"; std::exit(2); }
            return argv[++i];
        };
        if (arg == "--k") k = std::stoi(need(arg));
        else if (arg == "--n") N = std::stoi(need(arg));
        else if (arg == "--base") base_path = need(arg);
        else if (arg == "--threads") threads = std::stoi(need(arg));
        else if (arg == "--secs") secs = std::stod(need(arg));
        else if (arg == "--reduce-secs") reduce_secs = std::stod(need(arg));
        else if (arg == "--freeze-steps") freeze_steps = std::stoull(need(arg));
        else if (arg == "--keep-frozen") keep_frozen = true;
        else if (arg == "--drop-offset") drop_offset = std::stoi(need(arg));
        else if (arg == "--seed") seed = std::stoull(need(arg));
        else if (arg == "--auto-reduce") auto_reduce = true;
        else if (arg == "--verbose") verbose = true;
        else if (arg == "--out") out_dir = need(arg);
        else { std::cerr << "Unknown arg: " << arg << "\n"; return 2; }
    }

    if (k < 4 || k > 64) { std::cerr << "Supported range: 4 <= k <= 64\n"; return 2; }
    fs::create_directories(out_dir);

    Problem prob;
    prob.init(k);
    std::cout << "Ternary t=4 CA(?; t=4, k=" << k << ", v=3): M=" << prob.M
              << " subsets, total_tuples=" << prob.T_total << ", threads=" << threads << "\n";

    std::vector<uint8_t> cur_A;
    int base_N = 0, base_k = 0;
    if (!load_array(base_path, cur_A, base_N, base_k)) {
        std::cerr << "Failed to load base array " << base_path << "\n";
        return 2;
    }
    std::cout << "Loaded base " << base_path << ": " << base_N << " x " << base_k << "\n";

    int cur_N = N;
    if (mode == "extend") {
        if (cur_N < base_N) return 2;
        auto res = run_parallel_search(prob, cur_N, 1, &cur_A, base_N, base_k,
                                       threads, secs, freeze_steps, keep_frozen, seed, verbose, drop_offset);
        std::cout << "[extend N=" << cur_N << "] solved=" << res.solved
                  << " best_uncov=" << res.best_uncov
                  << " steps=" << res.total_steps
                  << " time=" << std::fixed << std::setprecision(2) << res.elapsed_sec << "s"
                  << " (" << std::setprecision(0) << (res.total_steps / std::max(0.001, res.elapsed_sec)) << " steps/s)\n";
        if (!res.solved) return 1;
        cur_A = std::move(res.best_A);
        std::string fn = out_dir + "/CA_" + std::to_string(cur_N) + "_4_" + std::to_string(k) + "_3.txt";
        save_array(fn, cur_A, cur_N, k);
        std::cout << "Saved " << fn << "\n";
    } else if (mode == "reduce") {
        cur_N = base_N;
        auto_reduce = true;
        if (base_k != k) return 2;
        uint64_t chk = independent_uncov_count(prob, cur_A, cur_N);
        if (chk != 0) { std::cerr << "Base array is not a CA (uncov=" << chk << ")\n"; return 2; }
    } else {
        std::cerr << "Unknown mode: " << mode << "\n";
        return 2;
    }

    if (auto_reduce) {
        int round_idx = 0;
        while (cur_N > static_cast<int>(VT)) {
            int next_N = cur_N - 1;
            auto res = run_parallel_search(prob, next_N, 2, &cur_A, cur_N, k,
                                           threads, reduce_secs, 0, false, seed + (++round_idx) * 100003ULL, verbose, drop_offset);
            std::cout << "[reduce N=" << cur_N << " -> " << next_N << "] solved=" << res.solved
                      << " best_uncov=" << res.best_uncov
                      << " steps=" << res.total_steps
                      << " time=" << std::fixed << std::setprecision(2) << res.elapsed_sec << "s"
                      << " (" << std::setprecision(0) << (res.total_steps / std::max(0.001, res.elapsed_sec)) << " steps/s)\n";
            if (!res.solved) break;
            cur_N = next_N;
            cur_A = std::move(res.best_A);
            std::string fn = out_dir + "/CA_" + std::to_string(cur_N) + "_4_" + std::to_string(k) + "_3.txt";
            save_array(fn, cur_A, cur_N, k);
            std::cout << "Saved " << fn << "\n";
        }
    }
    return 0;
}
