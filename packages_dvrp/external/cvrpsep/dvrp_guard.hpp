// DVRP-only safety adaptation for the CPL-1.0 CVRPSEP copy.
#ifndef DVRP_CVRPSEP_GUARD_HPP
#define DVRP_CVRPSEP_GUARD_HPP
#include <cstddef>
#include <functional>
#include <limits>
#include <stdexcept>
#include <unordered_map>
namespace DvrpCvrpsep {
struct Statistics { std::size_t polls{}, allocations{}, liveBytes{}, peakBytes{}, liveBlocks{}; };
class Guard {
public:
    Guard(std::function<void()> poll, Statistics& statistics, std::size_t maxBytes,
          std::size_t allocationLimit=std::numeric_limits<std::size_t>::max());
    ~Guard() noexcept;
    Guard(const Guard&)=delete;
    Guard& operator=(const Guard&)=delete;
    void poll();
    void* allocate(std::size_t);
    void* reallocate(void*,std::size_t);
    void release(void*);
private:
    std::function<void()> check_;
    Statistics& stats_;
    std::size_t maxBytes_, allocationLimit_;
    std::unordered_map<void*,std::size_t> blocks_;
};
Guard& active();
}
inline void DVRP_CVRPSEP_Poll() { DvrpCvrpsep::active().poll(); }
#endif
