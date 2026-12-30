// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "power_plan.h"
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace powerplan {
// This root-owned, volatile marker records which built-in preset replaced
// the full, protected hardware ceilings. It contains no writable user data.
inline constexpr auto sourcePath="/run/aorus-power-defaults/source";
// Optional service configuration. Slots 0, 1 and 2 have no timer.
inline constexpr int mainsPreset=1, batteryPreset=0;
static_assert(mainsPreset>=0 && mainsPreset<=2 && batteryPreset>=0 && batteryPreset<=2);
inline constexpr int automaticSlot(int ac){return ac==1?mainsPreset:batteryPreset;}
inline int readDefaultSource(){
    int fd=open(sourcePath,O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);
    if(fd<0)return -1;
    struct stat st{};
    char buf[2]{};
    bool ok=fstat(fd,&st)==0 && S_ISREG(st.st_mode) && st.st_uid==0 &&
            !(st.st_mode&0022) && read(fd,buf,sizeof buf)==1;
    close(fd);
    return ok&&(buf[0]=='0'||buf[0]=='1')?buf[0]-'0':-1;
}
inline bool knownDefault(const State& live,int ac,int marker){
    return (ac==0||ac==1)&&marker==ac&&live==defaults(automaticSlot(ac)).cpu;
}
inline bool originalCeilings(const State& live){
    for(int i=0;i<count;i++)if(live[i].mhz!=ceiling(i))return false;
    return true;
}
inline bool priorCeilings(const State& live,int marker){
    if(marker!=0&&marker!=1)return false;
    // KDE may already have changed the preferences on an adapter event.
    const auto prior=defaults(automaticSlot(marker));
    for(int i=0;i<count;i++)if(live[i].mhz!=prior.cpu[i].mhz)return false;
    return true;
}
inline bool allowedByEntry(const State& initial,const Plan& plan,bool ours){
    if(!plan.valid())return false;
    for(int i=0;i<count;i++){
        if(initial[i].mhz<800 || initial[i].mhz>ceiling(i))return false;
        if(!ours && plan.cpu[i].mhz>initial[i].mhz)return false;
    }
    return true;
}
} // namespace powerplan
