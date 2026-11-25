// Test-only bridge: production dynamics -> full-master Python oracle -> next event.
// RouteOpt GPL-3.0. No production optimization code is changed or called here.
#include "dynamic_controller.hpp"
#include "read_data_controller.hpp"
#include <iomanip>
#include <iostream>
#include <stdexcept>

using namespace RouteOpt::Application::DVRP;

int main(int argc, char** argv) {
    try {
        if (argc != 4) throw std::invalid_argument("expected instance.txt size prefix|spread");
        std::string file, name;
        int vehicles{}, dim{};
        double cap{};
        std::vector<std::vector<double>> data;
        DVRP_ReadDataController reader(2, argv, file, name, vehicles, cap, dim, data);
        const int n = std::stoi(argv[2]);
        if (n < 1 || n >= dim) throw std::invalid_argument("invalid customer prefix");
        const std::string selection = argv[3];
        if (selection != "prefix" && selection != "spread")
            throw std::invalid_argument("unknown selection");
        std::vector<int> originalIds;
        auto selected = std::vector<std::vector<double>>{data.front()};
        for (int i = 0; i < n; ++i) {
            const int id = selection == "prefix" || n == 1 ? i + 1 : 1 + i * (dim - 2) / (n - 1);
            originalIds.push_back(id);
            selected.push_back(data[id]);
            selected.back()[0] = i + 1; // Reader/dynamics require contiguous local IDs.
        }
        data = std::move(selected); // In-memory subset only; source TXT is unchanged.
        DynamicController controller(data, cap, name);
        std::cout << std::setprecision(17);
        for (;;) {
            const auto stage = controller.buildStageProblem();
            std::cout << "{\"stageId\":" << stage.stageId << ",\"tau\":" << stage.currentTime
                      << ",\"fixed\":" << stage.fixedCostAfterTau << ",\"originalCustomerIds\":[";
            for (std::size_t i = 0; i < originalIds.size(); ++i) {
                if (i) std::cout << ',';
                std::cout << originalIds[i];
            }
            std::cout << "],\"customers\":[";
            bool first = true;
            for (const auto& c : stage.customers) {
                if (!first) std::cout << ',';
                first = false;
                std::cout << '[' << c.id << ',' << c.location.x << ',' << c.location.y << ','
                          << c.demand << ',' << c.readyTime << ',' << c.dueDate << ',' << c.serviceTime << ']';
            }
            std::cout << "],\"starts\":[";
            auto emitStart = [](const StartSpec& s) {
                std::cout << '[' << s.startKey << ',' << s.location.x << ',' << s.location.y << ','
                          << s.startTime << ',' << s.remainingCapacity << ']';
            };
            emitStart(stage.originStart);
            for (const auto& s : stage.externalStarts) { std::cout << ','; emitStart(s); }
            std::cout << "],\"depot\":[" << stage.returnDepot.location.x << ','
                      << stage.returnDepot.location.y << ',' << stage.returnDepot.deadline << "]}" << std::endl;
            int count;
            if (!(std::cin >> count)) throw std::runtime_error("missing reference solution");
            if (count < 0) return 0; // Reference infeasible/interrupted: no plan committed.
            StageSolution solution;
            solution.stageId = stage.stageId;
            solution.status = SolveStatus::Optimal;
            for (int i = 0; i < count; ++i) {
                StageRoute r;
                int length;
                if (!(std::cin >> r.startKey >> length) || length < 0 || length > n)
                    throw std::runtime_error("bad route input");
                for (int j = 0, id; j < length; ++j) {
                    if (!(std::cin >> id)) throw std::runtime_error("incomplete route");
                    r.customerSequence.push_back(id);
                }
                solution.routes.push_back(std::move(r));
            }
            controller.acceptSolution(solution); // Independent production feasibility check.
            if (const auto next = controller.nextEventTime()) controller.advanceTo(*next);
            else {
                controller.finish();
                std::cout << "{\"done\":true,\"actualDistance\":"
                          << controller.state().cumulativeActualDistance << "}" << std::endl;
                return 0;
            }
        }
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
