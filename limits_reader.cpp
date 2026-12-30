// SPDX-License-Identifier: GPL-3.0-only
// Model-specific, fixed read-only package sampler. No MSR requests from clients.
#include <array>
#include <cpuid.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <linux/capability.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

namespace {
constexpr std::array<unsigned,11> bits={0,1,4,5,6,7,8,10,11,12,13};
constexpr unsigned power=(1u<<10)|(1u<<11);
constexpr unsigned mask=[](){unsigned m=0;for(auto b:bits)m|=1u<<b;return m;}();
constexpr bool supported(unsigned eax){return (eax&0x0fff0ff0u)==0x000b0670u;}
bool intel(){
    unsigned a,b,c,d;
    if(!__get_cpuid(0,&a,&b,&c,&d)||b!=0x756e6547||d!=0x49656e69||c!=0x6c65746e)return false;
    return __get_cpuid(1,&a,&b,&c,&d)&&supported(a)&&!(c&(1u<<31));
}
double boot(){
    timespec t{};
    if(clock_gettime(CLOCK_BOOTTIME,&t))std::abort();
    return t.tv_sec+t.tv_nsec/1e9;
}
struct Record{
    unsigned current=0,logged=0;
    long long n=0,limited=0;
    std::array<long long,11> hits{};
    void take(uint64_t value){
        current=value&mask;logged=(value>>16)&mask;
        ++n;if(current&power)++limited;
        for(size_t i=0;i<bits.size();++i)if(current&(1u<<bits[i]))++hits[i];
    }
    bool publish(double start,double now,int hz) const {
        int f=open(".sample.next",O_WRONLY|O_CREAT|O_TRUNC|O_NOFOLLOW|O_CLOEXEC,0640);
        if(f<0)return false;
        FILE *out=fdopen(f,"w");
        if(!out){close(f);return false;}
        fprintf(out,"{\"boot_s\":%.6f,\"start\":%.6f,\"hz\":%d,\"current\":%u,\"logged\":%u,"
                    "\"n\":%lld,\"limited\":%lld,\"hits\":[",now,start,hz,current,logged,n,limited);
        for(size_t i=0;i<bits.size();++i)fprintf(out,"%s%lld",i?",":"",hits[i]);
        fputs("]}\n",out);
        bool ok=!ferror(out);
        return fclose(out)==0&&ok&&rename(".sample.next","sample.json")==0;
    }
};
}
int main(int argc,char **argv){
    if(argc==2&&!strcmp(argv[1],"--test")){
        Record r;r.take(1u<<26);
        if(r.current||r.limited||r.logged!=(1u<<10))return 1;
        r.take(power|2u);r.take(1u<<11);
        return !(supported(0xb0671)&&!supported(0x906a3)&&r.hits[7]==1&&r.hits[8]==2&&r.limited==2&&r.n==3);
    }
    bool diagnostic=argc==2&&!strcmp(argv[1],"--diagnose");
    if((argc!=1&&!diagnostic)||!intel()||!geteuid())return 2;
    int fd=open("/dev/cpu/0/msr",O_RDONLY|O_CLOEXEC|O_NOFOLLOW);
    struct stat s{};
    if(fd<0||fstat(fd,&s)||!S_ISCHR(s.st_mode))return 3;
    __user_cap_header_struct h{_LINUX_CAPABILITY_VERSION_3,0};
    __user_cap_data_struct caps[2]{};
    if(prctl(PR_SET_NO_NEW_PRIVS,1,0,0,0)||syscall(SYS_capset,&h,caps)||
       chdir("/run/aorus-desk-limits"))return 4;
    Record r;
    double start=boot(),last=start;
    for(;;){
        uint64_t value=0;
        if(pread(fd,&value,sizeof(value),0x64f)!=sizeof(value))return 5;
        double now=boot();
        if(now-last>2){start=now;r=Record{};}
        last=now;r.take(value);
        int hz=diagnostic?10:2;
        if(((r.n-1)%(hz/2)==0||(diagnostic&&r.n==600))&&!r.publish(start,now,hz))return 6;
        if(diagnostic&&r.n>=600)return 0;
        usleep(1000000/hz);
    }
}
