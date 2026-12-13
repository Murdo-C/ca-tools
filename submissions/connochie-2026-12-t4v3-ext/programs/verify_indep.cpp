// Independent, dead-simple brute-force Covering Array verifier.
// Uses zero shared code or incremental indexing with any solver.
// Checks every C(k, t) column t-set directly by scanning all N rows into a flat v^t seen array.

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

static bool parse_array(const std::string& path, int v, std::vector<std::vector<int>>& rows) {
    std::ifstream in(path);
    if (!in) {
        std::cerr << "Error: cannot open " << path << "\n";
        return false;
    }
    std::string line;
    int min_val = 1000000, max_val = -1000000;
    bool has_val = false;
    while (std::getline(in, line)) {
        for (char& ch : line) {
            if (ch == ',' || ch == ';') ch = ' ';
        }
        std::istringstream iss(line);
        std::string tok;
        std::vector<int> row;
        while (iss >> tok) {
            std::string tl = tok;
            for (char& c : tl) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (tl == "-" || tl == "*" || tl == "x" || tl == "na" || tl == "-1") {
                row.push_back(-1);
            } else {
                int x = std::stoi(tok);
                row.push_back(x);
                if (!has_val || x < min_val) min_val = x;
                if (!has_val || x > max_val) max_val = x;
                has_val = true;
            }
        }
        if (!row.empty()) rows.push_back(std::move(row));
    }
    if (rows.empty()) {
        std::cerr << "Error: empty array\n";
        return false;
    }
    size_t k = rows[0].size();
    for (size_t i = 1; i < rows.size(); ++i) {
        if (rows[i].size() != k) {
            std::cerr << "Error: ragged row " << i << "\n";
            return false;
        }
    }
    if (has_val && min_val == 1 && max_val == v) {
        for (auto& r : rows) {
            for (int& x : r) {
                if (x != -1) x -= 1;
            }
        }
        min_val -= 1;
        max_val -= 1;
    }
    if (has_val && (min_val < 0 || max_val >= v)) {
        std::cerr << "Error: symbol out of range [0, " << (v - 1) << "]\n";
        return false;
    }
    return true;
}

int main(int argc, char** argv) {
    if (argc != 4) {
        std::cerr << "Usage: " << argv[0] << " FILE t v\n";
        return 2;
    }
    std::string path = argv[1];
    int t = std::stoi(argv[2]);
    int v = std::stoi(argv[3]);

    std::vector<std::vector<int>> rows;
    if (!parse_array(path, v, rows)) return 2;

    int N = static_cast<int>(rows.size());
    int k = static_cast<int>(rows[0].size());
    if (t < 1 || t > k) {
        std::cerr << "Error: invalid t=" << t << " for k=" << k << "\n";
        return 2;
    }

    uint64_t vt = 1;
    for (int i = 0; i < t; ++i) vt *= static_cast<uint64_t>(v);

    std::vector<int> cols(t);
    for (int i = 0; i < t; ++i) cols[i] = i;

    std::vector<uint8_t> seen(vt, 0);
    uint64_t gap_sets = 0;
    uint64_t missing_total = 0;
    std::vector<std::string> examples;

    while (true) {
        std::fill(seen.begin(), seen.end(), 0);
        uint64_t covered = 0;
        for (int r = 0; r < N; ++r) {
            uint64_t code = 0;
            bool ok = true;
            for (int j = 0; j < t; ++j) {
                int sym = rows[r][cols[j]];
                if (sym < 0 || sym >= v) {
                    ok = false;
                    break;
                }
                code = code * static_cast<uint64_t>(v) + static_cast<uint64_t>(sym);
            }
            if (ok && !seen[code]) {
                seen[code] = 1;
                covered++;
            }
        }
        if (covered < vt) {
            gap_sets++;
            missing_total += (vt - covered);
            if (examples.size() < 10) {
                uint64_t first_miss = 0;
                while (first_miss < vt && seen[first_miss]) first_miss++;
                std::ostringstream oss;
                oss << "columns (";
                for (int j = 0; j < t; ++j) {
                    if (j) oss << ", ";
                    oss << cols[j];
                }
                oss << ") tuple (";
                std::vector<int> tup(t);
                uint64_t tmp = first_miss;
                for (int j = t - 1; j >= 0; --j) {
                    tup[j] = static_cast<int>(tmp % static_cast<uint64_t>(v));
                    tmp /= static_cast<uint64_t>(v);
                }
                for (int j = 0; j < t; ++j) {
                    if (j) oss << ", ";
                    oss << tup[j];
                }
                oss << ")";
                examples.push_back(oss.str());
            }
        }

        // Next t-combination in lexicographical order
        int idx = t - 1;
        while (idx >= 0 && cols[idx] == k - t + idx) idx--;
        if (idx < 0) break;
        cols[idx]++;
        for (int j = idx + 1; j < t; ++j) cols[j] = cols[j - 1] + 1;
    }

    if (gap_sets == 0) {
        std::cout << "VERIFIED: CA(N=" << N << "; t=" << t << ", k=" << k << ", v=" << v << ")\n";
        return 0;
    }
    std::cout << "NOT A COVERING ARRAY: " << gap_sets << " column sets have gaps ("
              << missing_total << " missing tuples total)\n";
    for (const auto& ex : examples) {
        std::cout << "  missing: " << ex << "\n";
    }
    return 1;
}
