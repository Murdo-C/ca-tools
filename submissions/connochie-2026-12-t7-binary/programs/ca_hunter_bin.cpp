// Fast Binary (v=2) Multi-threaded Focused-Tabu + Breakout-Weighted Tabu + SA Covering Array Hunter
// Specialized for v=2, t <= 7, k <= 32:
//  - Uses 32-byte SubBits (128-bit zero_mask + 128-bit one_mask per subset) so eval_move stays L2-cache resident
//  - Uses uint32_t row_bits (L1-resident) to find d_H=1 candidates in 3 ops/row with zero subset_tuples array
//  - Uses uint8_t row_tuples and uint8_t cov (with overflow guard) for minimal memory footprint
//  - Built-in independent full-array verification before accepting any 0-uncovered solution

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

struct alignas(32) SubBits {
    uint64_t z[2];  // bit u is 1 iff cov[u] == 0
    uint64_t o[2];  // bit u is 1 iff cov[u] == 1
};

struct Problem {
    int t = 0;
    int k = 0;
    uint32_t vt = 0;
    uint32_t M = 0;
    uint32_t T_total = 0;
    std::vector<std::array<uint8_t, 8>> subset_cols;
    std::vector<uint32_t> subset_mask;
    // Packed (s << 3) | bit_pos where bit_pos = (t - 1 - j), so flipping col j flips bit (1u << bit_pos)
    std::vector<std::vector<uint32_t>> col_cs;

    void init(int t_, int k_) {
        t = t_;
        k = k_;
        vt = 1u << t;
        subset_cols.clear();
        subset_mask.clear();
        col_cs.assign(k, {});

        std::vector<int> cur(t);
        for (int i = 0; i < t; ++i) cur[i] = i;
        while (true) {
            uint32_t s_idx = static_cast<uint32_t>(subset_cols.size());
            std::array<uint8_t, 8> arr{};
            uint32_t mask = 0;
            for (int i = 0; i < t; ++i) {
                arr[i] = static_cast<uint8_t>(cur[i]);
                mask |= (1u << cur[i]);
                uint32_t bit_pos = static_cast<uint32_t>(t - 1 - i);
                col_cs[cur[i]].push_back((s_idx << 3) | bit_pos);
            }
            subset_cols.push_back(arr);
            subset_mask.push_back(mask);

            int idx = t - 1;
            while (idx >= 0 && cur[idx] == k - t + idx) idx--;
            if (idx < 0) break;
            cur[idx]++;
            for (int j = idx + 1; j < t; ++j) cur[j] = cur[j - 1] + 1;
        }
        M = static_cast<uint32_t>(subset_cols.size());
        T_total = M * vt;
    }
};

static bool load_binary_array(const std::string& path, std::vector<uint32_t>& row_bits, int& N_out, int& k_out) {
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
    if (k_out > 32) return false;
    int shift = (min_v == 1 && max_v == 2) ? 1 : 0;
    row_bits.assign(N_out, 0);
    for (int r = 0; r < N_out; ++r) {
        if (static_cast<int>(rows[r].size()) != k_out) return false;
        uint32_t b = 0;
        for (int c = 0; c < k_out; ++c) {
            int x = rows[r][c] - shift;
            if (x < 0 || x > 1) return false;
            if (x) b |= (1u << c);
        }
        row_bits[r] = b;
    }
    return true;
}

static void save_binary_array(const std::string& path, const std::vector<uint32_t>& row_bits, int k) {
    std::ofstream out(path);
    for (uint32_t b : row_bits) {
        for (int c = 0; c < k; ++c) {
            if (c) out << ' ';
            out << ((b >> c) & 1u);
        }
        out << '\n';
    }
}

static uint64_t independent_uncov_count(const Problem& prob, const std::vector<uint32_t>& row_bits) {
    uint64_t uncov = 0;
    const int N = static_cast<int>(row_bits.size());
    const int t = prob.t;
    const uint64_t full_lo = (prob.vt >= 64) ? ~0ULL : ((1ULL << prob.vt) - 1ULL);
    const uint64_t full_hi = (prob.vt > 64) ? ((prob.vt == 128) ? ~0ULL : ((1ULL << (prob.vt - 64)) - 1ULL)) : 0ULL;
    for (uint32_t s = 0; s < prob.M; ++s) {
        const auto& cols = prob.subset_cols[s];
        uint64_t seen0 = 0, seen1 = 0;
        for (int r = 0; r < N; ++r) {
            uint32_t b = row_bits[r];
            uint32_t code = 0;
            for (int j = 0; j < t; ++j) {
                code = (code << 1) | ((b >> cols[j]) & 1u);
            }
            if (code < 64) seen0 |= (1ULL << code);
            else seen1 |= (1ULL << (code - 64));
        }
        uint64_t miss0 = full_lo & ~seen0;
        uint64_t miss1 = full_hi & ~seen1;
        uncov += static_cast<uint64_t>(__builtin_popcountll(miss0) + __builtin_popcountll(miss1));
    }
    return uncov;
}

static std::vector<uint32_t> compute_unique_row_losses(const Problem& prob, const std::vector<uint32_t>& row_bits) {
    const int N = static_cast<int>(row_bits.size());
    const int t = prob.t;
    const uint32_t vt = prob.vt;
    std::vector<uint32_t> losses(N, 0);
    std::array<uint16_t, 128> cnt{};
    std::array<int32_t, 128> owner{};
    for (uint32_t s = 0; s < prob.M; ++s) {
        std::fill_n(cnt.begin(), vt, 0);
        const auto& cols = prob.subset_cols[s];
        for (int r = 0; r < N; ++r) {
            uint32_t b = row_bits[r];
            uint32_t code = 0;
            for (int j = 0; j < t; ++j) code = (code << 1) | ((b >> cols[j]) & 1u);
            if (cnt[code] == 0) owner[code] = r;
            cnt[code]++;
        }
        for (uint32_t u = 0; u < vt; ++u) {
            if (cnt[u] == 1) losses[owner[u]]++;
        }
    }
    return losses;
}

struct SolverState {
    const Problem& prob;
    int N;
    int t;
    std::vector<uint32_t> row_bits;
    std::vector<uint32_t> frozen_mask;
    std::vector<uint8_t> cov;
    std::vector<SubBits> sub_bits;
    std::vector<uint16_t> weight;
    std::vector<uint32_t> uncov_list;
    std::vector<int32_t> uncov_pos;
    std::vector<uint8_t> row_tuples;
    std::vector<uint64_t> tabu_until;
    bool cov_overflow = false;

    SolverState(const Problem& p, int n, bool need_weights)
        : prob(p), N(n), t(p.t),
          row_bits(n, 0),
          frozen_mask(n, 0),
          cov(p.T_total, 0),
          sub_bits(p.M),
          weight(need_weights ? p.T_total : 0, 1),
          uncov_pos(p.T_total, -1),
          row_tuples(static_cast<size_t>(n) * p.M, 0),
          tabu_until(static_cast<size_t>(n) * p.k, 0) {}

    void rebuild_tables() {
        std::fill(cov.begin(), cov.end(), 0);
        std::fill(uncov_pos.begin(), uncov_pos.end(), -1);
        uncov_list.clear();
        cov_overflow = false;

        const uint32_t M = prob.M;
        for (int r = 0; r < N; ++r) {
            uint32_t b = row_bits[r];
            uint8_t* rt = &row_tuples[static_cast<size_t>(r) * M];
            for (uint32_t s = 0; s < M; ++s) {
                const auto& cols = prob.subset_cols[s];
                uint32_t code = 0;
                for (int j = 0; j < t; ++j) code = (code << 1) | ((b >> cols[j]) & 1u);
                rt[s] = static_cast<uint8_t>(code);
                uint32_t u = (s << t) | code;
                if (cov[u] < 255) cov[u]++;
                else cov_overflow = true;
            }
        }
        const uint32_t vt = prob.vt;
        for (uint32_t s = 0; s < M; ++s) {
            SubBits sb{{0, 0}, {0, 0}};
            const uint32_t base = s << t;
            for (uint32_t code = 0; code < vt; ++code) {
                uint8_t c = cov[base | code];
                if (c == 0) {
                    sb.z[code >> 6] |= (1ULL << (code & 63));
                    uint32_t u = base | code;
                    uncov_pos[u] = static_cast<int32_t>(uncov_list.size());
                    uncov_list.push_back(u);
                } else if (c == 1) {
                    sb.o[code >> 6] |= (1ULL << (code & 63));
                }
            }
            sub_bits[s] = sb;
        }
    }

    inline int32_t eval_flip_unweighted(int r, int c) const {
        const uint8_t* __restrict rt = &row_tuples[static_cast<size_t>(r) * prob.M];
        const SubBits* __restrict sb_arr = sub_bits.data();
        const uint32_t* __restrict cs = prob.col_cs[c].data();
        const size_t len = prob.col_cs[c].size();
        int32_t d_uncov = 0;
        for (size_t i = 0; i < len; ++i) {
            uint32_t e = cs[i];
            uint32_t s = e >> 3;
            uint8_t oc = rt[s];
            uint8_t nc = oc ^ static_cast<uint8_t>(1u << (e & 7u));
            const SubBits& sb = sb_arr[s];
            d_uncov += static_cast<int32_t>((sb.o[oc >> 6] >> (oc & 63)) & 1ULL);
            d_uncov -= static_cast<int32_t>((sb.z[nc >> 6] >> (nc & 63)) & 1ULL);
        }
        return d_uncov;
    }

    inline std::pair<int32_t, int64_t> eval_flip_weighted(int r, int c) const {
        const uint8_t* __restrict rt = &row_tuples[static_cast<size_t>(r) * prob.M];
        const SubBits* __restrict sb_arr = sub_bits.data();
        const uint16_t* __restrict wt = weight.data();
        const uint32_t* __restrict cs = prob.col_cs[c].data();
        const size_t len = prob.col_cs[c].size();
        const int shift_t = t;
        int32_t d_uncov = 0;
        int64_t d_w = 0;
        for (size_t i = 0; i < len; ++i) {
            uint32_t e = cs[i];
            uint32_t s = e >> 3;
            uint8_t oc = rt[s];
            uint8_t nc = oc ^ static_cast<uint8_t>(1u << (e & 7u));
            const SubBits& sb = sb_arr[s];
            if ((sb.o[oc >> 6] >> (oc & 63)) & 1ULL) {
                d_uncov += 1;
                d_w += static_cast<int64_t>(wt[(s << shift_t) | oc]);
            }
            if ((sb.z[nc >> 6] >> (nc & 63)) & 1ULL) {
                d_uncov -= 1;
                d_w -= static_cast<int64_t>(wt[(s << shift_t) | nc]);
            }
        }
        return {d_uncov, d_w};
    }

    inline void apply_flip(int r, int c) {
        row_bits[r] ^= (1u << c);
        uint8_t* __restrict rt = &row_tuples[static_cast<size_t>(r) * prob.M];
        SubBits* __restrict sb_arr = sub_bits.data();
        uint8_t* __restrict cv = cov.data();
        const uint32_t* __restrict cs = prob.col_cs[c].data();
        const size_t len = prob.col_cs[c].size();
        const int shift_t = t;

        for (size_t i = 0; i < len; ++i) {
            uint32_t e = cs[i];
            uint32_t s = e >> 3;
            uint8_t oc = rt[s];
            uint8_t nc = oc ^ static_cast<uint8_t>(1u << (e & 7u));
            rt[s] = nc;

            uint32_t base = s << shift_t;
            uint32_t old_u = base | oc;
            uint32_t new_u = base | nc;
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
};

struct SearchResult {
    bool solved = false;
    uint32_t best_uncov = std::numeric_limits<uint32_t>::max();
    std::vector<uint32_t> best_bits;
    uint64_t total_steps = 0;
    double elapsed_sec = 0.0;
};

static SearchResult run_parallel_search(
    const Problem& prob, int N, int mode_type,
    const std::vector<uint32_t>* base_bits, int base_N, int base_k,
    int threads, double max_secs, uint64_t freeze_steps, uint64_t seed, bool verbose = false, int drop_offset = 0)
{
    std::atomic<bool> stop_flag{false};
    std::atomic<bool> solved_flag{false};
    std::atomic<uint32_t> global_best_uncov{std::numeric_limits<uint32_t>::max()};
    std::atomic<uint64_t> global_steps{0};
    std::mutex res_mtx;
    SearchResult final_res;

    std::vector<int> drop_candidates;
    if (mode_type == 2 && base_bits != nullptr) {
        auto losses = compute_unique_row_losses(prob, *base_bits);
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
            // 0: Pure Nurmela Focused Tabu (25% -> fastest!)
            // 1: Breakout-Weighted Focused Tabu (50%)
            // 2: Focused Tabu + gentle SA (25%)
            int strat = (tid % 2 == 1) ? 1 : ((tid % 4 == 2) ? 2 : 0);
            SolverState st(prob, N, strat == 1);

            bool freeze_active = false;
            uint64_t max_freeze = 0;
            if (mode_type == 1) {
                uint32_t base_mask = (base_k == 32) ? ~0u : ((1u << base_k) - 1u);
                for (int r = 0; r < base_N; ++r) {
                    uint32_t b = (*base_bits)[r];
                    for (int c = base_k; c < prob.k; ++c) {
                        if (rng() & 1ULL) b |= (1u << c);
                    }
                    st.row_bits[r] = b;
                    st.frozen_mask[r] = base_mask;
                }
                uint32_t full_mask = (prob.k == 32) ? ~0u : ((1u << prob.k) - 1u);
                for (int r = base_N; r < N; ++r) {
                    st.row_bits[r] = static_cast<uint32_t>(rng()) & full_mask;
                    st.frozen_mask[r] = 0;
                }
                st.rebuild_tables();
                // Greedy init on new cols
                std::vector<int> row_order(base_N);
                std::iota(row_order.begin(), row_order.end(), 0);
                for (int pass = 0; pass < 2; ++pass) {
                    std::shuffle(row_order.begin(), row_order.end(), rng);
                    for (int r : row_order) {
                        for (int c = base_k; c < prob.k; ++c) {
                            if (st.eval_flip_unweighted(r, c) < 0) st.apply_flip(r, c);
                        }
                    }
                }
                // Greedy init on extra rows
                std::vector<int> col_order(prob.k);
                std::iota(col_order.begin(), col_order.end(), 0);
                for (int r = base_N; r < N; ++r) {
                    uint32_t fixed_m = 0;
                    if ((tid % 2 == 0) && !st.uncov_list.empty()) {
                        uint32_t u = st.uncov_list[rng() % st.uncov_list.size()];
                        uint32_t s = u >> prob.t;
                        uint32_t code = u & (prob.vt - 1u);
                        const auto& cols = prob.subset_cols[s];
                        for (int j = 0; j < prob.t; ++j) {
                            int c = cols[j];
                            int want = (code >> (prob.t - 1 - j)) & 1u;
                            fixed_m |= (1u << c);
                            if (static_cast<int>((st.row_bits[r] >> c) & 1u) != want) {
                                st.apply_flip(r, c);
                            }
                        }
                    }
                    std::shuffle(col_order.begin(), col_order.end(), rng);
                    for (int c : col_order) {
                        if (fixed_m & (1u << c)) continue;
                        if (st.eval_flip_unweighted(r, c) < 0) st.apply_flip(r, c);
                    }
                }
                if (tid % 4 == 0) max_freeze = freeze_steps;
                else if (tid % 4 == 1) max_freeze = freeze_steps / 2;
                else if (tid % 4 == 2) max_freeze = freeze_steps * 2;
                else max_freeze = std::min<uint64_t>(freeze_steps, 2000);
                freeze_active = (max_freeze > 0);
            } else if (mode_type == 2) {
                int pick_idx = (tid + drop_offset) % std::min(base_N, std::max(4, threads + drop_offset));
                int drop_r = drop_candidates[pick_idx];
                int dst = 0;
                for (int r = 0; r < base_N; ++r) {
                    if (r == drop_r) continue;
                    st.row_bits[dst++] = (*base_bits)[r];
                }
                st.rebuild_tables();
            }

            uint32_t thread_best = static_cast<uint32_t>(st.uncov_list.size());
            std::vector<uint32_t> thread_best_bits = st.row_bits;
            {
                std::lock_guard<std::mutex> lk(res_mtx);
                if (thread_best < final_res.best_uncov) {
                    final_res.best_uncov = thread_best;
                    final_res.best_bits = st.row_bits;
                    global_best_uncov.store(thread_best, std::memory_order_relaxed);
                }
            }
            if (thread_best == 0 && independent_uncov_count(prob, st.row_bits) == 0) {
                std::lock_guard<std::mutex> lk(res_mtx);
                if (!solved_flag.exchange(true)) {
                    final_res.solved = true;
                    final_res.best_uncov = 0;
                    final_res.best_bits = st.row_bits;
                }
                stop_flag.store(true);
                return;
            }

            std::vector<CandMove> cands;
            cands.reserve(256);

            int tenure_min = (tid % 2 == 0) ? 5 : std::max(6, std::min(22, (N * prob.k) / 400));
            int tenure_span = (tid % 2 == 0) ? 8 : std::max(6, tenure_min);
            uint64_t step = 0;
            uint64_t last_improve_step = 0;
            uint64_t freeze_patience = 2500;
            uint64_t restore_patience = 6000;
            double sa_temp = 0.40;

            auto collect_cands_for_tuple = [&](uint32_t u, bool use_freeze) {
                uint32_t s = u >> prob.t;
                uint32_t code = u & (prob.vt - 1u);
                const auto& scols = prob.subset_cols[s];
                uint32_t mask = prob.subset_mask[s];
                uint32_t target_bits = 0;
                for (int j = 0; j < prob.t; ++j) {
                    if ((code >> (prob.t - 1 - j)) & 1u) {
                        target_bits |= (1u << scols[j]);
                    }
                }
                cands.clear();
                const uint32_t* rb = st.row_bits.data();
                if (!use_freeze) {
                    for (int r = 0; r < N; ++r) {
                        uint32_t diff = (rb[r] ^ target_bits) & mask;
                        if (diff && (diff & (diff - 1u)) == 0u) {
                            cands.push_back({r, __builtin_ctz(diff)});
                        }
                    }
                } else {
                    const uint32_t* fm = st.frozen_mask.data();
                    for (int r = 0; r < N; ++r) {
                        uint32_t diff = (rb[r] ^ target_bits) & mask;
                        if (diff && (diff & (diff - 1u)) == 0u && !(diff & fm[r])) {
                            cands.push_back({r, __builtin_ctz(diff)});
                        }
                    }
                }
                if (cands.empty()) {
                    int best_hd = prob.t + 1;
                    for (int r = 0; r < N; ++r) {
                        uint32_t diff = (rb[r] ^ target_bits) & mask;
                        uint32_t avail = use_freeze ? (diff & ~st.frozen_mask[r]) : diff;
                        if (!avail) continue;
                        int hd = __builtin_popcount(diff);
                        if (hd <= best_hd) {
                            if (hd < best_hd) {
                                best_hd = hd;
                                cands.clear();
                            }
                            while (avail) {
                                int c = __builtin_ctz(avail);
                                cands.push_back({r, c});
                                avail &= (avail - 1u);
                            }
                        }
                    }
                }
            };

            while (!stop_flag.load(std::memory_order_relaxed)) {
                if ((step & 15ULL) == 0) {
                    auto now = std::chrono::steady_clock::now();
                    double secs = std::chrono::duration<double>(now - t_start).count();
                    if (verbose && tid == 0 && (step % 1024ULL == 0) && step > 0) {
                        std::lock_guard<std::mutex> lk(res_mtx);
                        std::cout << "  [t=" << std::fixed << std::setprecision(1) << secs
                                  << "s tid0_step=" << step << "] cur=" << st.uncov_list.size()
                                  << " best=" << thread_best << " global=" << global_best_uncov.load() << "\n";
                    }
                    if (secs >= max_secs) {
                        stop_flag.store(true);
                        break;
                    }
                }

                if (freeze_active && (step >= max_freeze || (step - last_improve_step >= freeze_patience))) {
                    freeze_active = false;
                    st.row_bits = thread_best_bits;
                    st.rebuild_tables();
                    std::fill(st.tabu_until.begin(), st.tabu_until.end(), 0);
                    last_improve_step = step;
                }

                uint32_t cur_uncov = static_cast<uint32_t>(st.uncov_list.size());
                if (cur_uncov == 0) {
                    if (independent_uncov_count(prob, st.row_bits) == 0) {
                        std::lock_guard<std::mutex> lk(res_mtx);
                        if (!solved_flag.exchange(true)) {
                            final_res.solved = true;
                            final_res.best_uncov = 0;
                            final_res.best_bits = st.row_bits;
                        }
                        stop_flag.store(true);
                        break;
                    } else {
                        st.rebuild_tables();
                        cur_uncov = static_cast<uint32_t>(st.uncov_list.size());
                    }
                }

                uint32_t melt_margin = std::max<uint32_t>(50, thread_best / 2 + 25);
                uint64_t cur_restore_pat = (thread_best <= 10) ? 1200 : restore_patience;
                if (!freeze_active && ((cur_uncov > thread_best + melt_margin) || (step - last_improve_step >= cur_restore_pat))) {
                    st.row_bits = thread_best_bits;
                    st.rebuild_tables();
                    std::fill(st.tabu_until.begin(), st.tabu_until.end(), 0);
                    cur_uncov = static_cast<uint32_t>(st.uncov_list.size());
                    last_improve_step = step;
                    if (strat == 1) {
                        for (uint32_t uu : st.uncov_list) {
                            if (st.weight[uu] < 10000) st.weight[uu] += 1;
                        }
                    } else if (strat == 2) {
                        sa_temp = 0.50;
                    }
                    if (cur_uncov > 0) {
                        int kicks = (rng() % 3) + 1;
                        for (int q = 0; q < kicks; ++q) {
                            uint32_t uu = st.uncov_list[rng() % cur_uncov];
                            collect_cands_for_tuple(uu, false);
                            if (!cands.empty()) {
                                const auto& mv = cands[rng() % cands.size()];
                                st.apply_flip(mv.r, mv.c);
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
                        if (st.weight[cu] >= bw) {
                            bw = st.weight[cu];
                            u = cu;
                        }
                    }
                } else {
                    u = st.uncov_list[rng() % cur_uncov];
                }

                collect_cands_for_tuple(u, freeze_active);
                if (cands.empty()) {
                    if (freeze_active) {
                        freeze_active = false;
                        collect_cands_for_tuple(u, false);
                    }
                    if (cands.empty()) {
                        step++;
                        continue;
                    }
                }

                CandMove best_mv{-1, -1};
                int32_t best_du = std::numeric_limits<int32_t>::max();
                int64_t best_score = std::numeric_limits<int64_t>::max();
                int tie_count = 0;

                CandMove fallback_mv{-1, -1};
                int64_t fallback_score = std::numeric_limits<int64_t>::max();
                int32_t fallback_du = std::numeric_limits<int32_t>::max();
                int fallback_tie = 0;

                bool sa_accepted = false;
                if (strat == 2 && cands.size() > 1 && (rng() % 16 == 0)) {
                    const auto& mv = cands[rng() % cands.size()];
                    int32_t du = st.eval_flip_unweighted(mv.r, mv.c);
                    if (du <= 0 || std::uniform_real_distribution<double>(0.0, 1.0)(rng) < std::exp(-static_cast<double>(du) / sa_temp)) {
                        best_mv = mv;
                        sa_accepted = true;
                    }
                }

                if (!sa_accepted) {
                    if (strat == 1) {
                        for (const auto& mv : cands) {
                            auto [du, dw] = st.eval_flip_weighted(mv.r, mv.c);
                            int64_t new_uncov = static_cast<int64_t>(cur_uncov) + du;
                            if (new_uncov == 0) {
                                best_mv = mv;
                                break;
                            }
                            bool is_tabu = st.tabu_until[static_cast<size_t>(mv.r) * prob.k + mv.c] > step;
                            bool aspired = (new_uncov < static_cast<int64_t>(thread_best));
                            if (!is_tabu || aspired) {
                                if (dw < best_score || (dw == best_score && du < best_du)) {
                                    best_score = dw;
                                    best_du = du;
                                    best_mv = mv;
                                    tie_count = 1;
                                } else if (dw == best_score && du == best_du && (rng() % (++tie_count) == 0)) {
                                    best_mv = mv;
                                }
                            }
                            if (dw < fallback_score || (dw == fallback_score && du < fallback_du)) {
                                fallback_score = dw;
                                fallback_du = du;
                                fallback_mv = mv;
                                fallback_tie = 1;
                            } else if (dw == fallback_score && du == fallback_du && (rng() % (++fallback_tie) == 0)) {
                                fallback_mv = mv;
                            }
                        }
                    } else {
                        for (const auto& mv : cands) {
                            int32_t du = st.eval_flip_unweighted(mv.r, mv.c);
                            int64_t new_uncov = static_cast<int64_t>(cur_uncov) + du;
                            if (new_uncov == 0) {
                                best_mv = mv;
                                break;
                            }
                            bool is_tabu = st.tabu_until[static_cast<size_t>(mv.r) * prob.k + mv.c] > step;
                            bool aspired = (new_uncov < static_cast<int64_t>(thread_best));
                            if (!is_tabu || aspired) {
                                if (du < best_du) {
                                    best_du = du;
                                    best_mv = mv;
                                    tie_count = 1;
                                } else if (du == best_du && (rng() % (++tie_count) == 0)) {
                                    best_mv = mv;
                                }
                            }
                            if (du < fallback_du) {
                                fallback_du = du;
                                fallback_mv = mv;
                                fallback_tie = 1;
                            } else if (du == fallback_du && (rng() % (++fallback_tie) == 0)) {
                                fallback_mv = mv;
                            }
                        }
                    }
                    if (best_mv.r < 0) best_mv = fallback_mv;
                }

                if (best_mv.r >= 0) {
                    st.apply_flip(best_mv.r, best_mv.c);
                    uint64_t tenure = static_cast<uint64_t>(tenure_min + (rng() % tenure_span));
                    st.tabu_until[static_cast<size_t>(best_mv.r) * prob.k + best_mv.c] = step + tenure;

                    uint32_t after_uncov = static_cast<uint32_t>(st.uncov_list.size());
                    if (after_uncov < thread_best) {
                        thread_best = after_uncov;
                        thread_best_bits = st.row_bits;
                        last_improve_step = step;
                        if (after_uncov < global_best_uncov.load(std::memory_order_relaxed)) {
                            std::lock_guard<std::mutex> lk(res_mtx);
                            if (after_uncov < final_res.best_uncov) {
                                final_res.best_uncov = after_uncov;
                                final_res.best_bits = st.row_bits;
                                global_best_uncov.store(after_uncov, std::memory_order_relaxed);
                            }
                        }
                    }
                }

                uint64_t bump_interval = (thread_best <= 15) ? 150 : 800;
                if (strat == 1 && ((step - last_improve_step) % bump_interval == bump_interval - 1)) {
                    for (uint32_t uu : st.uncov_list) {
                        if (st.weight[uu] < 10000) st.weight[uu] += 1;
                    }
                }
                if (strat == 2) {
                    sa_temp = std::max(0.05, sa_temp * 0.9998);
                }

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
        std::cerr << "Usage: ca_hunter_bin <extend|reduce> --t T --k K [--n N] --base FILE "
                     "[--threads 8] [--secs 60] [--reduce-secs 45] [--freeze-steps 5000] "
                     "[--seed 42] [--auto-reduce] [--verbose] [--out DIR]\n";
        return 2;
    }
    std::string mode = argv[1];
    int t = 7, k = 0, N = 0;
    std::string base_path, out_dir = ".";
    int threads = 8;
    double secs = 60.0;
    double reduce_secs = 45.0;
    uint64_t freeze_steps = 5000;
    uint64_t seed = 20261212;
    bool auto_reduce = false;
    bool verbose = false;
    int drop_offset = 0;

    for (int i = 2; i < argc; ++i) {
        std::string arg = argv[i];
        auto need = [&](const std::string& name) -> std::string {
            if (i + 1 >= argc) {
                std::cerr << "Missing value for " << name << "\n";
                std::exit(2);
            }
            return argv[++i];
        };
        if (arg == "--t") t = std::stoi(need(arg));
        else if (arg == "--k") k = std::stoi(need(arg));
        else if (arg == "--n") N = std::stoi(need(arg));
        else if (arg == "--base") base_path = need(arg);
        else if (arg == "--threads") threads = std::stoi(need(arg));
        else if (arg == "--secs") secs = std::stod(need(arg));
        else if (arg == "--reduce-secs") reduce_secs = std::stod(need(arg));
        else if (arg == "--freeze-steps") freeze_steps = std::stoull(need(arg));
        else if (arg == "--seed") seed = std::stoull(need(arg));
        else if (arg == "--auto-reduce") auto_reduce = true;
        else if (arg == "--verbose") verbose = true;
        else if (arg == "--drop-offset") drop_offset = std::stoi(need(arg));
        else if (arg == "--out") out_dir = need(arg);
        else {
            std::cerr << "Unknown arg: " << arg << "\n";
            return 2;
        }
    }

    if (t < 2 || t > 7 || k < t || k > 32) {
        std::cerr << "Supported binary range: 2 <= t <= 7, t <= k <= 32\n";
        return 2;
    }
    fs::create_directories(out_dir);

    Problem prob;
    prob.init(t, k);
    std::cout << "Binary CA(?; t=" << t << ", k=" << k << ", v=2): M=" << prob.M
              << " subsets, total_tuples=" << prob.T_total << ", threads=" << threads << "\n";

    std::vector<uint32_t> cur_bits;
    int base_N = 0, base_k = 0;
    if (!load_binary_array(base_path, cur_bits, base_N, base_k)) {
        std::cerr << "Failed to load base array " << base_path << "\n";
        return 2;
    }
    std::cout << "Loaded base " << base_path << ": " << base_N << " x " << base_k << "\n";

    int cur_N = N;
    if (mode == "extend") {
        if (cur_N < base_N) return 2;
        auto res = run_parallel_search(prob, cur_N, 1, &cur_bits, base_N, base_k,
                                       threads, secs, freeze_steps, seed, verbose);
        std::cout << "[extend N=" << cur_N << "] solved=" << res.solved
                  << " best_uncov=" << res.best_uncov
                  << " steps=" << res.total_steps
                  << " time=" << std::fixed << std::setprecision(2) << res.elapsed_sec << "s"
                  << " (" << std::setprecision(0) << (res.total_steps / std::max(0.001, res.elapsed_sec)) << " steps/s)\n";
        if (!res.solved) return 1;
        cur_bits = std::move(res.best_bits);
        std::string fn = out_dir + "/CA_" + std::to_string(cur_N) + "_" + std::to_string(t) + "_"
                       + std::to_string(k) + "_2.txt";
        save_binary_array(fn, cur_bits, k);
        std::cout << "Saved " << fn << "\n";
    } else if (mode == "reduce") {
        cur_N = base_N;
        auto_reduce = true;
        if (base_k != k) return 2;
        uint64_t chk = independent_uncov_count(prob, cur_bits);
        if (chk != 0) {
            std::cerr << "Base array is not a CA (uncov=" << chk << ")\n";
            return 2;
        }
    } else {
        std::cerr << "Unknown mode: " << mode << "\n";
        return 2;
    }

    if (auto_reduce) {
        int round_idx = 0;
        while (cur_N > static_cast<int>(prob.vt)) {
            int next_N = cur_N - 1;
            auto res = run_parallel_search(prob, next_N, 2, &cur_bits, cur_N, k,
                                           threads, reduce_secs, 0, seed + (++round_idx) * 100003ULL, verbose, drop_offset);
            std::cout << "[reduce N=" << cur_N << " -> " << next_N << "] solved=" << res.solved
                      << " best_uncov=" << res.best_uncov
                      << " steps=" << res.total_steps
                      << " time=" << std::fixed << std::setprecision(2) << res.elapsed_sec << "s"
                      << " (" << std::setprecision(0) << (res.total_steps / std::max(0.001, res.elapsed_sec)) << " steps/s)\n";
            if (!res.solved) break;
            cur_N = next_N;
            cur_bits = std::move(res.best_bits);
            std::string fn = out_dir + "/CA_" + std::to_string(cur_N) + "_" + std::to_string(t) + "_"
                           + std::to_string(k) + "_2.txt";
            save_binary_array(fn, cur_bits, k);
            std::cout << "Saved " << fn << "\n";
        }
    }
    return 0;
}
