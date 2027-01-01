#pragma once

#include "devices/linear_devices.hpp"
#include "linalg/solver.hpp"

#include <chrono>
#include <cstddef>
#include <span>
#include <vector>

namespace spice::solver {

/*
 * Central Dimensioned Newton & Continuation Controller (ARCH-EQ-002).
 *
 * Solves the general modified-nodal DAE residual:
 *   R(x) = F(x, t) + alpha * Q(x, t) + history = 0
 * with analytical Jacobian:
 *   J(x) = dF/dx + alpha * dQ/dx + gmin * I_nodes
 *
 * Convergence requires BOTH:
 *   - Dimensional residual tolerance (iabstol for KCL rows, vabstol for voltage rows)
 *   - Dimensional update tolerance (vabstol for node voltages, iabstol for branch currents)
 *   - Independent linear backward-error acceptance (<= max_backward_error)
 *   - Mandatory physical final solve at gmin = 0 and source_scale = 1.0.
 */

struct NewtonOptions {
    std::size_t max_iterations{100};
    double vabstol{1.0e-10};           /* V */
    double iabstol{1.0e-12};           /* A */
    double reltol{1.0e-8};
    double max_backward_error{1.0e-10};
    double max_voltage_step{0.5};      /* Smooth step-size limiter for steep exponentials (V) */
    bool enable_gmin_stepping{true};
    bool enable_source_stepping{true};
};

struct NewtonReport {
    bool converged{false};
    std::size_t iterations{0};
    std::size_t linear_solves{0};
    bool used_gmin_continuation{false};
    bool used_source_continuation{false};
    double final_gmin_siemens{0.0};
    double max_scaled_residual{0.0};
    double max_scaled_update{0.0};
    double worst_backward_error{0.0};
};

/* Optional direct-stage output for transient devices whose stamps do
 * not depend on the Newton iteration number. Never cache across steps. */
struct ConvergedStamps {
    std::vector<double> f, q, g, c;
    bool valid{false};
};

// Sampled wall times. Newton includes assembly, factor/solve and backward error.
// Step includes Newton and the accepted sample callback, excluding writer drain.
struct TransientProfile {
    std::size_t attempts{}, sampled{}, step_ns{}, newton_ns{}, device_ns{},
        linear_ns{}, error_ns{}, record_ns{};
};

class SampleTimer {
    using Clock = std::chrono::steady_clock;
    std::size_t* counter_;
    Clock::time_point start_;
public:
    SampleTimer(TransientProfile* p, std::size_t TransientProfile::*field)
        : counter_(p ? &(p->*field) : nullptr), start_(p ? Clock::now() : Clock::time_point{}) {}
    ~SampleTimer() {
        if (counter_) *counter_ += std::chrono::duration_cast<std::chrono::nanoseconds>(
            Clock::now() - start_).count();
    }
};

// Per-analysis capacity only. Each trial rewrites its state and numerical stamps.

struct NewtonScratch {
    std::vector<double> f;
    std::vector<double> q;
    std::vector<double> f_lim;
    std::vector<double> q_lim;
    std::vector<double> g;
    std::vector<double> c;
    std::vector<double> jac;
    std::vector<double> res;
    std::vector<double> rhs;
    std::vector<double> dx;
    std::vector<double> x_cand;
    std::vector<double> trial;
    bool step_limited{false};

    void resize(std::uint32_t dim, std::size_t nnz) {
        f.resize(dim);
        q.resize(dim);
        f_lim.resize(dim);
        q_lim.resize(dim);
        g.resize(nnz);
        c.resize(nnz);
        jac.resize(nnz);
        res.resize(dim);
        rhs.resize(dim);
        dx.resize(dim);
        x_cand.resize(dim);
    }

};

struct NewtonProblem {
    double time_s{0.0};
    double temperature_k{300.15};
    dae::AnalysisMode mode{dae::AnalysisMode::OperatingPoint};
    double alpha{0.0};                   /* 0 for DC, 1/h for BE, 2/h for Trap */
    double f_scale{1.0};                 /* 1.0 for DC/BE, 1.0 for Trap when history = F_prev - 2/h Q_prev */
    ConvergedStamps* converged_stamps{nullptr};
    std::size_t* device_bypasses{nullptr};
    std::size_t* predicted_devices{nullptr}; // Optional counter owned by the transient analysis.
    TransientProfile* profile{nullptr};
    NewtonScratch* workspace{nullptr};
    bool autonomous_soi{false}; // Explicit time- and iteration-independent provider contract.
    std::span<const double> history;     /* Optional length=dim additive constant vector */
    std::size_t* certified_iterates{nullptr}; // Optional count of final probes avoided.
    std::size_t* osdi_calls{nullptr}; // Actual Newton descriptor evaluations, including probes.
};

[[nodiscard]] core::Diagnostic solve_newton(
    devices::CompiledPlan& plan,
    linalg::RealLinearSolver& linear_solver,
    const NewtonProblem& problem,
    const NewtonOptions& opts,
    std::vector<double>& in_out_x,
    NewtonReport& out_report);

}  // namespace spice::solver
