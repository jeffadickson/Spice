// Native ABI regression runner. One process owns one GPU session and closes once.
#define NOMINMAX
#include <windows.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <limits>
#include <random>
#include <stdexcept>
#include <string>
using Solve = int(*)(unsigned,const double*,const double*,double*);
using Error = const char*(*)();
static void require(bool ok,const std::string& message) { if(!ok) throw std::runtime_error(message); }
int main(int argc,char** argv) {
    if(argc!=2) return 2;
    HMODULE module=LoadLibraryA(argv[1]); if(!module) return 3;
    auto solve=reinterpret_cast<Solve>(GetProcAddress(module,"spice_intel_solve"));
    auto error=reinterpret_cast<Error>(GetProcAddress(module,"spice_intel_error"));
    auto close=reinterpret_cast<int(*)()>(GetProcAddress(module,"spice_intel_close"));
    unsigned cases=0; int exit=0;
    try {
        require(solve && error && close,"missing ABI exports");
        auto check=[&](double g,double load,double voltage) {
            // Two independently clamped ports. KCL gives i_in=load-g*voltage;
            // this analytical relation is independent of the Krylov algorithm.
            const double a[]={g,0,1,0, 0,g,0,1, 1,0,0,0, 0,1,0,0};
            const double b[]={load,0,voltage,0}; double x[]={97,97,97,97};
            const int status=solve(4,a,b,x);
            require(status==0,std::string("known solution: ")+error());
            const double expected[]={voltage,0,load-g*voltage,0};
            for(unsigned i=0;i<4;++i) require(std::abs(x[i]-expected[i])<=2e-12*std::max(std::abs(expected[i]),1e-100),"analytical forward error");
            for(unsigned i=0;i<4;++i) {
                double r=-b[i],scale=std::abs(b[i]);
                for(unsigned j=0;j<4;++j){const double term=a[i*4+j]*x[j];r+=term;scale+=std::abs(term);}
                require(std::isfinite(r) && (scale==0 ? r==0 : std::abs(r)/scale<=1e-10),"original physical backward error");
            }
            ++cases;
        };
        // Frozen original failing values, plus neighboring loads. Do not round.
        for(double load:{0.,4.000002458001504e-13,1.200001254388334e-12,2.4000004408251365e-12})
            check(.019999999998000003,load,.39999999999999997);
        // Uniform scale covariance includes tiny NORMAL loads, not zero fills.
        for(int exponent:{-100,-60,-20,0,20,60,100}) {
            const double scale=std::pow(10.,exponent);
            check(.019999999998000003,2.4000004408251365e-12*scale,.39999999999999997*scale);
        }
        std::mt19937 rng(2026120203);
        for(unsigned i=0;i<12;++i) {
            const double scale=std::pow(10.,int(rng()%81)-40);
            check(.019999999998000003,(1.+rng()%30)*1e-13*scale,.39999999999999997*scale);
        }
        // Admission failures must preserve the caller's output transactionally.
        double a[]={1}, b[]={1}, x[]={97};
        require(solve(0,a,b,x)!=0 && x[0]==97,"zero dimension refusal"); ++cases;
        require(solve(1,nullptr,b,x)!=0 && x[0]==97,"null matrix refusal"); ++cases;
        a[0]=std::numeric_limits<double>::quiet_NaN();
        require(solve(1,a,b,x)!=0 && x[0]==97,"nonfinite matrix refusal"); ++cases;
        a[0]=1;b[0]=std::numeric_limits<double>::infinity();
        require(solve(1,a,b,x)!=0 && x[0]==97,"nonfinite RHS refusal"); ++cases;
        a[0]=0;b[0]=1;
        require(solve(1,a,b,x)!=0 && x[0]==97,"zero row refusal"); ++cases;
        const double singular[]={1,1,1,1},contradiction[]={1,2};double untouched[]={97,97};
        require(solve(2,singular,contradiction,untouched)!=0 && untouched[0]==97 && untouched[1]==97,"inconsistent singular refusal"); ++cases;
        std::cout<<cases<<" native cases passed; randomized seed2026120203\n";
    } catch(const std::exception& e){std::cerr<<"after "<<cases<<" cases: "<<e.what()<<"\n";exit=1;}
    if(close && close()!=0) exit=1;
    FreeLibrary(module); return exit;
}


