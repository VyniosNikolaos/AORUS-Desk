// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#ifdef DESK_TEST
#error "The memory test backend cannot access CPU policy files"
#endif
#include "power_plan.h"
#include "desk_platform.h"
#include <charconv>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

namespace powerplan {
constexpr auto cpus="/sys/devices/system/cpu/";
inline string value(int fd){
    char buf[128];
    ssize_t n=pread(fd,buf,sizeof buf,0);
    if(n<=0||n==ssize_t(sizeof buf))return {};
    return string(buf,n-(buf[n-1]=='\n'));
}
inline string attr(const string& path){
    int fd=open(path.c_str(),O_RDONLY|O_CLOEXEC|O_NOFOLLOW);
    if(fd<0)return {};
    string result=value(fd);close(fd);return result;
}
inline int integer(const string& s){
    int x=-1;
    auto end=s.data()+s.size();
    auto r=std::from_chars(s.data(),end,x);
    return r.ec==std::errc{}&&r.ptr==end?x:-1;
}
inline string policy(int i){return string(cpus)+"cpufreq/policy"+std::to_string(i)+"/";}
struct Sys {
    int nodes[count][2];
    Sys(){for(auto& row:nodes)for(int& fd:row)fd=-1;}
    Sys(const Sys&)=delete;
    Sys& operator=(const Sys&)=delete;
    ~Sys(){for(auto& row:nodes)for(int fd:row)if(fd>=0)close(fd);}
    string ac;
    bool busy=false;
    static constexpr auto adapter="/sys/class/power_supply/ADP1/online";
    bool init(bool control){
        ac=attr(adapter);
        if(!supportedBins || !deskplatform::board().verified() ||
           (ac!="0"&&ac!="1") || !supported())return false;
        for(int i=0;i<count;i++){
            const string id=std::to_string(i);
            const string group=i>=16?id:std::to_string(i&~1)+"-"+std::to_string(i|1);
            if(attr(string(cpus)+"cpu"+id+"/topology/thread_siblings_list")!=group ||
               attr(policy(i)+"affected_cpus")!=id ||
               attr(policy(i)+"scaling_driver")!="intel_pstate" ||
               integer(attr(policy(i)+"cpuinfo_max_freq"))!=hardware(i)*1000 ||
               integer(attr(policy(i)+"base_frequency"))!=base(i)*1000)return false;
            for(int j=0;j<2;j++){
                auto path=policy(i)+(j?"energy_performance_preference":"scaling_max_freq");
                int fd=open(path.c_str(),(control?O_RDWR:O_RDONLY)|O_CLOEXEC|O_NOFOLLOW);
                if(fd<0)return false;
                nodes[i][j]=fd;
            }
        }
        // Exclude another controller instance without creating any lock files.
        if(!control||flock(nodes[0][0],LOCK_EX|LOCK_NB)==0)return true;
        busy=errno==EWOULDBLOCK;
        return false;
    }
    bool supported()const{
        if(attr(string(cpus)+"online")!="0-31" || attr(adapter)!=ac ||
           attr(string(cpus)+"intel_pstate/status")!="active" ||
           attr(string(cpus)+"intel_pstate/no_turbo")!="0")return false;
        for(int i=0;i<count;i++)
            if(attr(policy(i)+"scaling_governor")!="powersave" ||
               attr(policy(i)+"scaling_min_freq")!="800000")return false;
        return true;
    }
    int get(int i,bool pref)const{
        auto s=value(nodes[i][pref]);
        if(pref)return hint(s);
        int n=integer(s);
        return n>0&&n%1000==0?n/1000:-1;
    }
    State read()const{
        State out{};
        for(int i=0;i<count;i++)out[i]={get(i,false),get(i,true)};
        return out;
    }
    void pauseReadback()const{usleep(1000);}
    bool put(int i,bool pref,int n)const{
        if(pref?(n<0 || n>=4):(n<800 || n>ceiling(i)))return false;
        string s=pref?string(hints[n]):std::to_string(n*1000);
        s+='\n';
        return pwrite(nodes[i][pref],s.data(),s.size(),0)==ssize_t(s.size());
    }
};
} // namespace powerplan
