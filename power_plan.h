// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "power_topology.h"
#include <array>
#include <algorithm>
#include <sstream>
#include <string>
#include <string_view>
#include <optional>

// All limits are in MHz. Each physical P-core's two threads must agree.
namespace powerplan {
using std::string;
constexpr int count=32;
inline constexpr std::array names{"Quiet","Comfort","Work","Sprint","Max"};
inline constexpr int profileCount=int(names.size());
inline constexpr int defaultMinutes(int slot){return slot==4?5:slot==3?10:0;}
inline constexpr std::array<const char*,4> hints{"power","balance_power","balance_performance","performance"};
inline int base(int i){return i<16?2200:1600;}
inline int hardware(int i){return protectedCpu(i)?5800:i<16?5600:4100;}
inline int ceiling(int i){return protectedCpu(i)?base(i):hardware(i);}
struct Policy {
    int mhz=0,epp=-1;
    bool operator==(const Policy&)const=default;
};
using State=std::array<Policy,count>;
inline int hint(std::string_view s){
    for(int i=0;i<4;i++)if(hints[i]==s)return i;
    return -1;
}
struct Plan {
    int slot=0;
    State cpu{};
    bool operator==(const Plan&)const=default;
    bool valid()const{
        if(slot<0||slot>=profileCount)return false;
        for(int i=0;i<count;i++){
            const auto v=cpu[i];
            if(v.mhz<800||v.mhz%100||v.mhz>ceiling(i)||(slot==0&&v.mhz>base(i))||
               v.epp<0||v.epp>3||(i<16 && i%2 && v!=cpu[i-1]))return false;
        }
        return true;
    }
    string encode()const{
        std::ostringstream out;
        out<<slot;
        for(auto v:cpu)out<<' '<<v.mhz<<' '<<v.epp;
        return out.str();
    }
    static std::optional<Plan> parse(const string& encoded){
        std::istringstream input(encoded);
        Plan p;
        if(!(input>>p.slot))return {};
        for(auto &v:p.cpu)if(!(input>>v.mhz>>v.epp))return {};
        if(!p.valid()||p.encode()!=encoded)return {};
        return p;
    }
};
inline Plan defaults(int slot){
    static constexpr int p[]{2200,3200,4000,5000,5600},e[]{1600,2600,3200,4100,4100};
    static constexpr int bias[]{1,1,2,2,3};
    static_assert(std::size(p)==profileCount && std::size(e)==profileCount && std::size(bias)==profileCount);
    Plan plan{slot};
    for(int i=0;i<count;i++)plan.cpu[i]={protectedCpu(i)?base(i):i<16?p[slot]:e[slot],bias[slot]};
    return plan;
}
struct Request {
    Plan plan;
    int minutes=0;
    static std::optional<Request> parse(const string& msg){
        if(msg.size()>512)return {};
        std::istringstream in(msg);
        int minutes=-1;
        if(!(in>>minutes)||minutes<0||minutes>120)return {};
        auto prefix=std::to_string(minutes)+" ";
        if(!msg.starts_with(prefix))return {};
        auto p=Plan::parse(msg.substr(prefix.size()));
        if(!p || (defaultMinutes(p->slot) && !minutes))return {};
        return Request{*p,minutes};
    }
};
} // namespace powerplan
