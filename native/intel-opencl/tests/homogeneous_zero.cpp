#include "../homogeneous_zero.hpp"
#include <algorithm>
#include <iostream>
#include <numeric>
#include <random>
#include <stdexcept>

static void require(bool condition) { if (!condition) throw std::runtime_error("zero-constraint contract failed"); }
int main() {
    // Reverse row order requires propagation, not just a single forward sweep.
    const double a[] = {1,2,0, 0,3,4, 0,0,5}, b[] = {0,0,0};
    require(homogeneous_zero_columns(3,a,b) == std::vector<bool>({true,true,true}));
    const double nonzero[] = {0,0,1};
    require(homogeneous_zero_columns(3,a,nonzero) == std::vector<bool>({false,false,false}));
    // A tiny coefficient remains a real dependency; two free variables cannot
    // be discarded, and a homogeneous cycle supplies no singleton implication.
    const double tiny[] = {1,1e-270, 0,1}, free_rhs[] = {0,1};
    require(homogeneous_zero_columns(2,tiny,free_rhs) == std::vector<bool>({false,false}));
    const double cycle[] = {1,-1, -1,1}, zero_rhs[] = {0,0};
    require(homogeneous_zero_columns(2,cycle,zero_rhs) == std::vector<bool>({false,false}));
    // Independent known solutions challenge soundness under arbitrary row and
    // column permutations. A final nonzero variable must never become forced.
    std::mt19937 rng(2026113002);
    for (unsigned trial=0; trial<256; ++trial) {
        unsigned n=2+rng()%30;
        std::vector<unsigned> rows(n), cols(n);
        std::iota(rows.begin(),rows.end(),0); std::iota(cols.begin(),cols.end(),0);
        std::shuffle(rows.begin(),rows.end(),rng); std::shuffle(cols.begin(),cols.end(),rng);
        std::vector<double> matrix(n*n,0), rhs(n,0);
        for(unsigned i=0;i<n-1;++i) {
            matrix[rows[i]*n+cols[i]]=1;
            if(i+1<n-1) matrix[rows[i]*n+cols[i+1]]=2;
        }
        matrix[rows[n-1]*n+cols[n-1]]=1; rhs[rows[n-1]]=3;
        const auto zeros=homogeneous_zero_columns(n,matrix.data(),rhs.data());
        for(unsigned i=0;i<n;++i) require(zeros[cols[i]] == (i<n-1));
    }
    std::cout << "4 deterministic contracts and 256 permuted known-solution cases passed; seed 2026113002\n";
}
