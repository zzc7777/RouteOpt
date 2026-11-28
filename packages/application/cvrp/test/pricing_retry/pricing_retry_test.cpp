// Copyright (c) 2026. GPL-3.0, matching the production RouteOpt source.
// Execute the real extracted orchestration method with deterministic pool operations.
// This test isolates retry control flow; real-instance tests cover labels and pricing.
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

enum class PRICING_LEVEL { EXACT };
struct Step { bool forward; bool out_of_memory = false; bool complete = true; };

struct CVRP_Pricing {
    std::vector<Step> steps;
    size_t cursor = 0;
    int generation = 0, forward_generation = -1, backward_generation = -1;
    int allocations = 0, initializations = 0, concatenations = 0, statistics = 0;
    bool if_short_memory = false, if_exact_labeling_finished = false, if_exact_cg_finished = false;

    template<bool dir, bool last_half, bool complete, bool symmetry, PRICING_LEVEL level>
    void runLabeling(double budget) {
        if (budget != 17.25) throw std::runtime_error("budget changed during retry");
        if (cursor >= steps.size()) throw std::runtime_error("unexpected extra labeling call");
        const auto step = steps[cursor++];
        if (step.forward != dir) throw std::runtime_error("wrong retry direction");
        if constexpr (!dir) {
            if (forward_generation != generation)
                throw std::runtime_error("backward retry retained stale forward pool");
        }
        if_short_memory = step.out_of_memory;
        if_exact_labeling_finished = step.complete;
        if (!step.out_of_memory && step.complete) {
            if constexpr (dir) forward_generation = generation;
            else backward_generation = generation;
        }
    }
    void reallocateLabel() { ++allocations; ++generation; }
    template<bool symmetry> void initializeLabels() { ++initializations; }
    template<bool symmetry> int concatenateCols_prior_forward() {
        if (forward_generation != generation || (!symmetry && backward_generation != generation))
            throw std::runtime_error("concatenating different pool generations");
        ++concatenations;
        return 7;
    }
    template<bool symmetry> void updateDominanceStatics() { ++statistics; }
    template<bool symmetry> int generateColumnsByExact(double budget);
};

#include "production_exact_method.inc"

int main(int argc, char **argv) {
    try {
        if (argc != 2) throw std::runtime_error("expected scenario");
        const std::string name = argv[1];
        const Step f{true}, b{false}, fs{true, true}, bs{false, true};
        const Step fi{true, false, false}, bi{false, false, false};
        CVRP_Pricing p;
        bool symmetry = false, completed = true;
        int allocations = 0;
        if (name == "ordinary") p.steps = {f,b};
        else if (name == "symmetric") { p.steps = {fs,f}; symmetry = true; allocations = 1; }
        else if (name == "forward_once") { p.steps = {fs,f,b}; allocations = 1; }
        else if (name == "forward_twice") { p.steps = {fs,fs,f,b}; allocations = 2; }
        else if (name == "backward_once") { p.steps = {f,bs,f,b}; allocations = 1; }
        else if (name == "backward_twice") { p.steps = {f,bs,f,bs,f,b}; allocations = 2; }
        else if (name == "both_directions") { p.steps = {fs,f,bs,f,b}; allocations = 2; }
        else if (name == "retry_forward_short") { p.steps = {f,bs,fs,f,b}; allocations = 2; }
        else if (name == "retry_forward_stop") { p.steps = {f,bs,fi}; allocations = 1; completed = false; }
        else if (name == "forward_stop") { p.steps = {fi}; completed = false; }
        else if (name == "backward_stop") { p.steps = {f,bi}; completed = false; }
        else if (name == "retry_backward_stop") { p.steps = {f,bs,f,bi}; allocations = 1; completed = false; }
        else throw std::runtime_error("unknown scenario");
        const int result = symmetry ? p.generateColumnsByExact<true>(17.25) : p.generateColumnsByExact<false>(17.25);
        if (p.cursor != p.steps.size() || p.allocations != allocations || p.initializations != allocations ||
            p.if_exact_cg_finished != completed || p.concatenations != int(completed) ||
            p.statistics != int(completed) || result != (completed ? 7 : 0))
            throw std::runtime_error("wrong calls, completion flag, or output");
        std::cout << name << " passed\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
