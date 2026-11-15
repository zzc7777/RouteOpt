#include "cvrp.hpp"
using namespace RouteOpt;
using namespace RouteOpt::Application::CVRP;

void check(bool condition, const char *message) {
    if (!condition) throw std::logic_error(message);
}

void run(int raw, bool hasSolution, bool closes, double bound=1261.8) {
    BbNode node;
    CVRPSolver app;
    node.solver.result={raw, hasSolution, true, 1261.8, bound};
    bool stopped=false;
    try { app.terminateByMIP(&node); }
    catch (const std::runtime_error &e) {
        stopped=true;
        check(std::string(e.what()).find("unresolved") != std::string::npos, "unexpected failure");
    }
    check(node.if_terminate==closes && stopped==!closes, "incorrect node termination");
    check(app.updates==(hasSolution ? 1 : 0), "solution not consumed exactly once");
    check(node.solver.reads==(hasSolution ? 1 : 0), "read unavailable solution");
    check(std::abs(app.ub-(hasSolution ? 1261.8 : 1262.2))<1e-6, "incumbent lost");
}

int main() {
    try {
        run(101, true, true);
        run(102, true, true, 1261.71);
        run(102, true, false, 1261.7);
        run(103, false, true);
        run(101, false, false);
        for (int raw: {104, 105, 107, 109, 111, 113, 116, 127, 131}) run(raw, true, false);
        for (int raw: {0, 1, 106, 108, 110, 112, 114, 115, 117, 118, 119, 132, 999})
            run(raw, false, false);
        for (int mode=0; mode<3; ++mode) {
            BbNode node;
            CVRPSolver app;
            if (mode==0) app.resourceFeasible=false;
            if (mode==1) node.solver.x=.5;
            if (mode==2) node.solver.x=std::numeric_limits<double>::quiet_NaN();
            bool rejected=false;
            try { app.terminateByMIP(&node); } catch (const std::runtime_error &) { rejected=true; }
            check(rejected && !node.if_terminate && app.ub==1262.2, "invalid witness closed/updated");
        }
        std::cout << "final MIP production flow cases passed\n";
        return 0;
    } catch (const std::exception &e) { std::cerr << e.what() << '\n'; return 1; }
}
