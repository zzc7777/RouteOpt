// GPL-3.0, matching RouteOpt. Real orchestration methods; deterministic leaf operations.
// This test validates safe control flow, not the correctness of label dominance.
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

enum class PRICING_LEVEL { EXACT };
struct Rcc {};
struct R1c {};
struct Brc {};
constexpr const char *SMALL_PHASE_SEPARATION = "";
void printHeadLines(const char *) {}
void printTimeMessage(const char *, double) {}
struct TimeSetter {
    template<class F> static double measure(F f) { f(); return 0.; }
};
struct Timer { void report() {} };
Timer glob_timer;

struct CVRP_Pricing {
    enum class Stop { None, Memory, Time, Concat };
    Stop stop = Stop::None;
    bool stop_forward = true, empty_backward = false, skip = false;
    bool if_arc_elimination_succeed = false, if_short_memory = false;
    bool if_exact_labeling_finished = true;
    int idx_glo = 10, label_assign = 20, deleted = 0, jumps = 0;
    double arc_elimination_time = 17.25, opt_gap = 0.;
    std::vector<std::string> calls;

    template<bool dir, bool symmetry> void concatenatePhaseInArcElimination() {
        calls.push_back(dir ? "CF" : "CB");
        if (!dir && empty_backward) return;
        if (idx_glo >= label_assign) throw std::runtime_error("concatenation reads full label pool");
        if (stop == Stop::Concat && dir == stop_forward) if_arc_elimination_succeed = false;
    }
    template<bool dir, bool last_half, bool complete, bool symmetry, PRICING_LEVEL level>
    void runLabeling(double budget) {
        static_assert(last_half && !complete && level == PRICING_LEVEL::EXACT);
        if (budget != arc_elimination_time) throw std::runtime_error("wrong labeling budget");
        calls.push_back(dir ? "LF" : "LB");
        if (idx_glo >= label_assign) throw std::runtime_error("labeling continues with full label pool");
        // Mirrors production: this entry resets short-memory; memory exhaustion
        // does NOT clear exact-finished. That is why both flags must be checked.
        if_short_memory = false;
        if_exact_labeling_finished = true;
        if (dir == stop_forward && stop == Stop::Memory) {
            idx_glo = label_assign;
            if_short_memory = true;
        }
        if (dir == stop_forward && stop == Stop::Time) if_exact_labeling_finished = false;
    }
    bool determineIfArcElimination(double, double, double &) {
        if_arc_elimination_succeed = false;
        return !skip;
    }
    template<bool dir> void populateTellWhichBin4ArcElimination() {}
    void priceConstraints(const std::vector<Rcc> &, const std::vector<R1c> &,
                          const std::vector<Brc> &, const std::vector<double> &) {}
    template<bool symmetry> void eliminateBucketArcs(int &, int &) { ++deleted; }
    template<bool symmetry> void obtainJumpArcs(int &, int &) { ++jumps; }
    template<bool symmetry> void runLabelingForArcElimination();
    template<bool symmetry> void eliminateArcs(const std::vector<Rcc> &, const std::vector<R1c> &,
        const std::vector<Brc> &, const std::vector<double> &, double, double, double &,
        int &, int &, int &, int &);
    void invoke(bool symmetry) {
        double gap = 1.;
        int fa = 0, ba = 0, fj = 0, bj = 0;
        if (symmetry) eliminateArcs<true>({}, {}, {}, {}, 100., 2., gap, fa, ba, fj, bj);
        else eliminateArcs<false>({}, {}, {}, {}, 100., 2., gap, fa, ba, fj, bj);
    }
};

#include "production_arc_labeling.inc"
#include "production_eliminate_arcs.inc"

int main(int argc, char **argv) {
    try {
        if (argc != 2) throw std::runtime_error("expected scenario");
        const std::string name = argv[1];
        CVRP_Pricing p;
        using Stop = CVRP_Pricing::Stop;
        bool symmetry = name.find("symmetric") != std::string::npos;
        bool retry = name.find("retry_") == 0;
        if (name == "skip") p.skip = true;
        else if (name.find("memory") != std::string::npos) p.stop = Stop::Memory;
        else if (name.find("timeout") != std::string::npos) p.stop = Stop::Time;
        else if (name.find("concat_failure") != std::string::npos) p.stop = Stop::Concat;
        else if (name != "ordinary" && name != "symmetric") throw std::runtime_error("unknown scenario");
        p.stop_forward = name.find("backward_") != 0;
        p.empty_backward = name == "forward_memory_empty_backward";
        const bool success = p.stop == Stop::None && !p.skip;
        p.invoke(symmetry);
        std::vector<std::string> expected;
        if (!p.skip) {
            expected.push_back("CF");
            if (!(p.stop == Stop::Concat && p.stop_forward)) {
                expected.push_back("LF");
                if (!symmetry && !(p.stop_forward && p.stop != Stop::None)) {
                    expected.push_back("CB");
                    if (!(p.stop == Stop::Concat && !p.stop_forward)) expected.push_back("LB");
                }
            }
        }
        if (p.calls != expected || p.if_arc_elimination_succeed != success ||
            p.deleted != int(success) || p.jumps != int(success))
            throw std::runtime_error("wrong call order or incomplete labeling used to delete arcs");
        if (retry) {
            // A subsequent normal CG has rebuilt its pool before another attempt.
            p.idx_glo = 10;
            p.stop = Stop::None;
            p.if_exact_labeling_finished = true;
            p.calls.clear();
            p.invoke(false);
            if (!p.if_arc_elimination_succeed || p.if_short_memory || p.deleted != 1 || p.jumps != 1 ||
                p.calls != std::vector<std::string>{"CF", "LF", "CB", "LB"})
                throw std::runtime_error("safe retry did not recover");
        }
        std::cout << name << " passed\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
