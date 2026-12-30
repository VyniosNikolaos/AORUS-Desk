// SPDX-License-Identifier: GPL-3.0-only
// Optional, explicitly requested Intel package energy reader for this laptop.
// Open only the package-0 energy counter. Drop privileges before streaming.
// No device or command line arguments, no daemon, no writes to the system.
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <grp.h>
#include <poll.h>
#include <pwd.h>
#include <sys/prctl.h>
#include <unistd.h>
#include <ctime>
#include <string_view>

static long long value(int fd) {
    char buf[64]{};
    auto n=pread(fd,buf,sizeof(buf)-1,0);
    long long x=0;
    if(n<=0 || std::from_chars(buf,buf+n,x).ec!=std::errc{} || x<0) return -1;
    return x;
}
static double boot() {
    timespec t{};
    clock_gettime(CLOCK_BOOTTIME,&t);
    return t.tv_sec+1e-9*t.tv_nsec;
}
static double watts(long long last,long long now,long long range,double period) {
    if(last<0 || now<0 || range<=0 || period<1 || period>4) return -1;
    double w=(now>=last ? now-last : range-last+now)/(period*1e6);
    return w>=0 && w<500?w:-1;
}
int main(int argc,char **argv){
    if(argc==2 && !strcmp(argv[1],"--test")){
        return !(watts(10000000,40000000,50000000,2)==15 &&
                 watts(45000000,5000000,50000000,2)==5 &&
                 watts(10,20,50,12)<0 && watts(-1,20,50,2)<0);
    }
    if(argc!=1) return 1;
    const char* user=getenv("PKEXEC_UID");
    uid_t uid=0;
    if(geteuid()!=0 || !user) return 2;
    auto parsed=std::from_chars(user,user+strlen(user),uid);
    if(parsed.ec!=std::errc{} || *parsed.ptr || !uid) return 2;
    auto pw=getpwuid(uid);
    if(!pw || !pw->pw_gid) return 2;
    auto gid=pw->pw_gid;
    int dir=open("/sys/class/powercap/intel-rapl:0",O_DIRECTORY|O_RDONLY|O_CLOEXEC);
    if(dir<0) return 3;
    auto node=[dir](const char *name){return openat(dir,name,O_RDONLY|O_NOFOLLOW|O_CLOEXEC);};
    char name[32]{};
    int label=node("name"),rangeFd=node("max_energy_range_uj");
    int energy=node("energy_uj");
    if(label<0 || rangeFd<0 || energy<0 || read(label,name,sizeof(name)-1)<=0 ||
       std::string_view(name)!="package-0\n") return 3;
    close(dir);close(label);
    if(setgroups(0,nullptr) || setresgid(gid,gid,gid) || setresuid(uid,uid,uid) ||
       prctl(PR_SET_NO_NEW_PRIVS,1,0,0,0) || getuid()!=uid || geteuid()!=uid) return 4;
    long long range=value(rangeFd),prev=value(energy);
    close(rangeFd);
    if(range<=0 || prev<0) return 5;
    double start=boot(),last=start;
    pollfd input{STDIN_FILENO,POLLIN,0};
    while(boot()-start<1800 && poll(&input,1,2000)==0){
        auto curr=value(energy);
        double t=boot();
        if(curr<0) return 5;
        auto w=watts(prev,curr,range,t-last);
        if(w>=0) {printf("%.3f %.2f\n",t,w);fflush(stdout);}
        prev=curr;last=t;
    }
    return 0;
}
