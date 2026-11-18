// DVRP-only safety adaptation for the CPL-1.0 CVRPSEP copy.
#include "dvrp_guard.hpp"
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <new>
#include <utility>
namespace DvrpCvrpsep {
namespace { thread_local Guard* current=nullptr; }
Guard& active() {
    if(!current)throw std::logic_error("CVRPSEP requires an active allocation/cancellation scope");
    return *current;
}
Guard::Guard(std::function<void()> poll,Statistics& statistics,std::size_t maxBytes,std::size_t limit)
    :check_(std::move(poll)),stats_(statistics),maxBytes_(maxBytes),allocationLimit_(limit) {
    if(current)throw std::logic_error("nested CVRPSEP scope is not supported");
    stats_={};current=this;
}
Guard::~Guard() noexcept {
    // Do not call the callback or library cleanup here: it may itself be cancelled.
    for(const auto& block:blocks_)std::free(block.first);
    stats_.liveBytes=stats_.liveBlocks=0;current=nullptr;
}
void Guard::poll() { ++stats_.polls;check_(); }
void* Guard::allocate(std::size_t n) {
    poll();n=std::max(n,std::size_t(1));
    if(n>maxBytes_ || stats_.liveBytes>maxBytes_-n || stats_.allocations>=allocationLimit_)throw std::bad_alloc{};
    void* p=std::malloc(n);if(!p)throw std::bad_alloc{};
    try {blocks_.emplace(p,n);}catch(...){std::free(p);throw;}
    ++stats_.allocations;++stats_.liveBlocks;stats_.liveBytes+=n;
    stats_.peakBytes=std::max(stats_.peakBytes,stats_.liveBytes);return p;
}
void* Guard::reallocate(void* p,std::size_t n) {
    if(!p)return allocate(n);
    const auto size=blocks_.at(p);
    // Allocate/copy/free keeps the old block registered if allocation or tracking fails.
    auto* q=allocate(n);std::memcpy(q,p,std::min(size,n));release(p);return q;
}
void Guard::release(void* p) {
    if(!p)return;
    auto it=blocks_.find(p);if(it==blocks_.end())throw std::logic_error("unknown CVRPSEP allocation");
    stats_.liveBytes-=it->second;--stats_.liveBlocks;blocks_.erase(it);std::free(p);
}
}
