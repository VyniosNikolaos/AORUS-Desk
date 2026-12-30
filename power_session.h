// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "power_default.h"

namespace powerplan {
// The backend supplies only CPU policy values. A session owns only fields it
// actually changed. A charger event or another writer must never start a fight.
template<class IO> struct Session {
    IO& device;
    State initial,expected;
    const bool managedEntry;
    std::optional<Plan> held,previous;
    long long deadline=0;
    explicit Session(IO& d,int marker=-1):device(d),initial(d.read()),expected(initial),
        managedEntry(knownDefault(initial,d.ac=="1"?1:d.ac=="0"?0:-1,marker)){}
    bool supported()const{
        for(int i=0;i<count;i++){
            const Policy v=initial[i];
            if(v.mhz<800 || v.mhz>ceiling(i) ||
               v.epp<0 || v.epp>=4)return false;
        }
        return device.supported();
    }
    bool unchanged()const{return device.supported()&&device.read()==expected;}
    bool fits(const Plan& p)const{
        return allowedByEntry(initial,p,managedEntry);
    }
    // A successful sysfs store can precede publication of the new policy.
    // Wait only on the exact old value. Never retry over a third-party limit.
    int readback(int i,bool pref,int before){
        int value=device.get(i,pref);
        for(int tries=0;value==before && tries<200;tries++){
            device.pauseReadback();
            value=device.get(i,pref);
        }
        return value;
    }
    // Apply and restore share the same base-frequency ceiling on the protected P-cores.
    // First lower clocks, next set preferences, then raise clocks if needed.
    bool move(const State& target,bool restore){
        bool clean=true;
        for(int pass=0;pass<3;pass++)for(int j=0;j<count;j++){
            const int i=j;
            bool pref=pass==1;
            int& was=pref?expected[i].epp:expected[i].mhz;
            const int to=pref?target[i].epp:target[i].mhz;
            if(was==to || (!pref && (pass==0)!=(to<was)))continue;
            if(device.get(i,pref)!=was){
                if(!restore)return false;
                clean=false;continue;
            }
            const bool ok=device.put(i,pref,to);
            const int actual=ok?readback(i,pref,was):device.get(i,pref);
            // If the request was accepted but never became visible, cancel the
            // queued request before unwinding the other fields. A failed
            // cancellation must be reported even if the old limit still shows.
            if(!restore && ok && actual==was){
                if(device.get(i,pref)!=was || !device.put(i,pref,was))was=to;
                return false;
            }
            if(ok||actual==to)was=to;
            if(!ok||actual!=to){
                if(!restore)return false;
                clean=false;
            }
        }
        return clean && device.read()==target;
    }
    bool close(){
        held.reset();previous.reset();deadline=0;
        return move(initial,true);
    }
    bool apply(Request req,long long now){
        if(!fits(req.plan)||req.minutes<0||req.minutes>120||
           (defaultMinutes(req.plan.slot) && !req.minutes)||!unchanged())return false;
        if(!move(req.plan.cpu,false)||!unchanged())return false;
        // A temporary replacement of another timer keeps the original return point.
        if(!req.minutes)previous.reset();
        else if(!deadline)previous=held;
        deadline=req.minutes?now+60LL*req.minutes:0;
        held=req.plan;
        return true;
    }
    bool expire(){
        if(!previous)return close();
        Plan p=*previous;
        return apply({p,0},0);
    }
};

// Only the fixed automatic presets can be selected here. A charger change
// may lift a previous automatic cap, never an unidentified lower limit.
template<class IO,class Publish> bool applyDefault(Session<IO>& s,int marker,Publish publish){
    if(!s.supported() || !s.unchanged())return false;
    const int ac=s.device.ac=="1"?1:s.device.ac=="0"?0:-1;
    if(ac<0)return false;
    const auto p=defaults(automaticSlot(ac));
    const bool ours=priorCeilings(s.initial,marker);
    if(!allowedByEntry(s.initial,p,ours))return false;
    const bool full=ours||originalCeilings(s.initial);
    if(!s.move(p.cpu,false)||!s.unchanged()||!publish(full?ac:-1)){
        s.close();
        return false;
    }
    return true;
}
} // namespace powerplan
