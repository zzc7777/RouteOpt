/* RouteOpt DVRP, GPL-3.0. Shared, solver-independent configuration and telemetry.
 * Profiles select existing policies; they do not supply routes, upper bounds or proofs. */
#ifndef ROUTEOPT_DVRP_SOLVER_PROFILE_HPP
#define ROUTEOPT_DVRP_SOLVER_PROFILE_HPP
#include "bp_controller.hpp"
#include <iosfwd>
#include <span>
#include <string_view>

namespace RouteOpt::Application::DVRP {
struct SolverProfile {
    std::string name{"legacy"};
    BpOptions options{BranchStrategy::None, PricingBackend::PlainLabeling};
    bool initialLm{}; // Simulation override at time zero only; options specify the subsequent stages.
};
struct SolverArguments {
    std::string file;
    SolverProfile profile;
};
// legacy preserves the historical production defaults. baseline is the frozen
// static-gap configuration. aligned is a separately labelled tuning candidate.
SolverProfile makeSolverProfile(std::string_view name);
// A fixed allowlist, not an arbitrary member setter. key excludes the leading --.
void applySolverOption(SolverProfile&, std::string_view key, std::string_view value);
void validateSolverProfile(const SolverProfile&);
// Arguments exclude argv[0]. A profile is applied before all explicit overrides,
// independent of its position on the command line. --help is handled by main.
SolverArguments parseSolverArguments(std::span<const std::string_view> arguments);

// Locale-independent canonical option fields and non-cryptographic identity.
// The identity is NOT a source hash or an optimality certificate.
std::string solverOptionFields(const BpOptions&);
std::string solverOptionsId(const BpOptions&);
void writeSolverRunLog(std::ostream&, const BpOptions&);
void writeEffectiveSolverProfile(std::ostream&, const SolverProfile&, std::string_view solverBackend);
// Shared observational event. LP detail timings are INCLUDED in lp_total_seconds;
// they must not be added again to total elapsed time. Does not mutate any state.
void writeSolverMetrics(std::ostream&, const BpResult&);
}
#endif
