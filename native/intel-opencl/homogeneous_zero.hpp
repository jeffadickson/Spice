#pragma once
#include <vector>

// Exact implications of homogeneous rows, not a linear solver. Starting with
// singleton rows, a row with just one not-yet-zero variable forces that variable
// to zero too. Every nonzero coefficient participates, regardless of magnitude.
// Callers admit finite dense n-by-n input and still audit the ORIGINAL system
// after applying the result. Nonhomogeneous rows never supply implications.
inline std::vector<bool> homogeneous_zero_columns(unsigned n, const double* a, const double* b) {
    std::vector<bool> zero(n, false);
    std::vector<unsigned> count(n, 0), pending;
    std::vector<std::vector<unsigned>> rows_by_column(n);
    auto admit = [&](unsigned column) {
        if (!zero[column]) { zero[column] = true; pending.push_back(column); }
    };
    for (unsigned row = 0; row < n; ++row) {
        if (b[row] != 0) continue;
        unsigned last = 0;
        for (unsigned column = 0; column < n; ++column) if (a[row*n+column] != 0) {
            ++count[row]; last = column; rows_by_column[column].push_back(row);
        }
        if (count[row] == 1) admit(last);
    }
    // Each column is queued once; each nonzero homogeneous coefficient is
    // visited once here. The final-unknown scan occurs at most once per row.
    for (unsigned cursor = 0; cursor < pending.size(); ++cursor) {
        for (unsigned row : rows_by_column[pending[cursor]]) {
            if (--count[row] != 1) continue;
            for (unsigned column = 0; column < n; ++column)
                if (a[row*n+column] != 0 && !zero[column]) { admit(column); break; }
        }
    }
    return zero;
}
