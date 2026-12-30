// SPDX-License-Identifier: GPL-3.0-only
// AORUS Desk CPU-only session. No service, user paths, file arguments or shell.
// --check opens every file read-only. Only a separate, interactive pkexec
// session can open policy descriptors for writing. Drop root before commands.
#include "power_channel.h"
#include "power_sys.h"
#include "power_default.h"
#include <csignal>
#include <cstring>
#include <ctime>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <grp.h>
#include <poll.h>
#include <pwd.h>
#include <sys/file.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {
using namespace powerplan;
long long now(){
    timespec t{};
    if(clock_gettime(CLOCK_BOOTTIME,&t)!=0){stopped=1;return 0;}
    return t.tv_sec;
}
bool releaseRoot(){
    auto id=getenv("PKEXEC_UID");
    int uid=id?integer(id):-1;
    struct stat input{};
    if(geteuid()!=0 || uid<=0 || fstat(STDIN_FILENO,&input) || !S_ISFIFO(input.st_mode))return false;
    auto user=getpwuid(uid);
    if(!user || !user->pw_gid)return false;
    auto gid=user->pw_gid;
    return !setgroups(0,nullptr)&&!setresgid(gid,gid,gid)&&!setresuid(uid,uid,uid)&&
        !prctl(PR_SET_NO_NEW_PRIVS,1,0,0,0)&&!prctl(PR_SET_DUMPABLE,0)&&
        getuid()==uid_t(uid)&&geteuid()==uid_t(uid);
}
}
int main(int argc,char** argv){
    if(argc!=2)return 2;
    bool check=!strcmp(argv[1],"--check");
    if(!check && (strcmp(argv[1],"--session")||geteuid()!=0||!getenv("PKEXEC_UID")))return 2;
    Sys sys;
    if(!sys.init(!check))return fail("Check AC, CPU layout, Intel P-state, 800 MHz minimums and other sessions.");
    if(!check&&!releaseRoot())return fail("Could not isolate CPU session.");
    Session<Sys> s(sys,readDefaultSource());
    if(!s.supported())return fail("Unexpected CPU policy or missing base-frequency safeguard. Settings unchanged.");
    setvbuf(stdout,nullptr,_IOLBF,0);
    if(check){
        for(int j=0;j<profileCount;j++)printf("%s: %s\n",names[j],s.fits(defaults(j))?"fits":"exceeds a starting ceiling");
        puts("Read-only CPU check complete.");return 0;
    }
    return serve(s,now);
}
