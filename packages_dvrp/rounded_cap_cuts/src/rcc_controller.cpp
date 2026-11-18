/* Copyright (c) 2025 Zhengzhong (Ricky) You. RouteOpt, GPL-3.0.
 * DVRP adaptation of rounded_cap_cuts/coefficient_getter/include/get_rcc_coefficient.hpp
 * RCC_FORM_1 and chg_rc_getter/src/get_chg_rcc_rc.cpp: count EVERY internal connection.
 * No depot projection, strengthened representation or separator is used here. */
#include "rcc_controller.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>
namespace RouteOpt::RCCs {
namespace {
std::uint64_t integer(double x) {
    // Doubles above this boundary cannot distinguish all successive integers.
    if(!std::isfinite(x) || x<0 || x>9007199254740991. || std::floor(x)!=x)
        throw std::invalid_argument("RCC demand/capacity outside exact nonnegative integer range");
    return static_cast<std::uint64_t>(x);
}
}
int internalRhs(std::span<const double> demands,double capacity) {
    const auto q=integer(capacity);
    if(q==0 || demands.empty() || demands.size()>static_cast<std::size_t>(std::numeric_limits<int>::max()))
        throw std::invalid_argument("RCC needs positive Q and a nonempty bounded customer set");
    std::uint64_t sum=0;
    for(double demand:demands) {
        const auto d=integer(demand);
        if(d>q)throw std::invalid_argument("RCC customer demand exceeds standard capacity");
        if(sum>std::numeric_limits<std::uint64_t>::max()-d)throw std::overflow_error("RCC demand sum overflow");
        sum+=d;
    }
    const auto vehicles=sum/q+(sum%q!=0);
    if(vehicles>demands.size())throw std::logic_error("negative RCC RHS");
    return static_cast<int>(demands.size()-vehicles);
}
bool internalConnection(const Cuts::CutDefinition& c,int from,int to) {
    return std::binary_search(c.customers.begin(),c.customers.end(),from)
        && std::binary_search(c.customers.begin(),c.customers.end(),to);
}
int internalCoefficient(const Cuts::CutDefinition& c,std::span<const int> seq) {
    int total=0;
    for(std::size_t j=1;j<seq.size();++j)if(internalConnection(c,seq[j-1],seq[j])) {
        if(total==std::numeric_limits<int>::max())throw std::overflow_error("RCC coefficient overflow");
        ++total;
    }
    return total;
}
}
