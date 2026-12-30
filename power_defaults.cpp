// SPDX-License-Identifier: GPL-3.0-only
// System one-shot. No command interface, profile files or user-provided paths.
#include "power_session.h"
#include "power_sys.h"
#include <cstdio>
#include <cerrno>

using namespace powerplan;
namespace {
bool publish(int source){
    if(source<0)return !unlink(sourcePath)||errno==ENOENT;
    const string temp=string(sourcePath)+".new";
    const char value=char('0'+source);
    int fd=open(temp.c_str(),O_WRONLY|O_CREAT|O_TRUNC|O_CLOEXEC|O_NOFOLLOW,0644);
    if(fd<0)return false;
    bool ok=write(fd,&value,1)==1;
    if(close(fd)!=0)ok=false;
    if(ok && rename(temp.c_str(),sourcePath)==0)return true;
    unlink(temp.c_str());
    return false;
}
}
int main(int argc,char**){
    if(argc!=1||geteuid()!=0)return 2;
    // Allow KDE to update its preference and a previous Desk session to
    // release its exclusive lock. Re-sample if a plug bounces during a write.
    for(int attempt=0;attempt<5;attempt++){
        usleep(300000);
        auto ac=attr(Sys::adapter);
        usleep(700000);
        if((ac!="0"&&ac!="1") || ac!=attr(Sys::adapter))continue;
        Sys device;
        if(!device.init(true)){
            if(device.busy){
                if(attempt<2)continue;
                puts("Manual CPU session in progress. Leaving it unchanged.");
                return 0;
            }
            continue;
        }
        if(ac!=device.ac)continue;
        Session<Sys> s(device);
        if(!applyDefault(s,readDefaultSource(),publish)){
            if(ac!=attr(Sys::adapter))continue;
            fputs("Unexpected CPU policy, stricter limits or readback failure. Check CPU policies.\n",stderr);
            return 1;
        }
        if(ac!=attr(Sys::adapter))continue;
        printf("Verified %s on %s. All 32 policies match.\n",names[automaticSlot(ac=="1")],ac=="1"?"AC":"battery");
        return 0;
    }
    fputs("Could not verify the adapter state or CPU layout.\n",stderr);
    return 1;
}
