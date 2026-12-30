// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <array>
#include <fstream>
#include <string>

namespace powerplan {
using BoostBins = std::array<int, 16>;

// The two highest-rated P-core pairs vary by processor. Bind the guard to
// their factory ratings, never to the user's current scaling_max_freq.
inline bool validBins(const BoostBins& bins){
    int high=0;
    for(int i=0;i<16;i+=2){
        if(bins[i]!=bins[i+1])return false;
        if(bins[i]==5800)++high;
        else if(bins[i]!=5600)return false;
    }
    return high==2;
}
inline BoostBins detectBins(){
    BoostBins bins{};
#ifdef DESK_TEST
    bins.fill(5600);
    for(int i:{2,3,14,15})bins[i]=5800;
#else
    for(int i=0;i<16;i++){
        std::ifstream input("/sys/devices/system/cpu/cpufreq/policy"+
                            std::to_string(i)+"/cpuinfo_max_freq");
        int khz=0;
        if(!(input>>khz) || khz%1000)return {};
        bins[i]=khz/1000;
    }
#endif
    return bins;
}
inline const auto boostBins=detectBins();
inline const bool supportedBins=validBins(boostBins);
inline bool protectedCpu(int i){
    return i>=0&&i<16&&(!supportedBins||boostBins[i]==5800);
}
} // namespace powerplan
