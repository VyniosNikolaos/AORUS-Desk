// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "power_session.h"
#include <csignal>
#include <poll.h>
#include <cstdio>
#include <unistd.h>

namespace powerplan {
inline volatile sig_atomic_t stopped=0;
inline void stop(int){stopped=1;}
inline int fail(const char* reason){fprintf(stderr,"%s\n",reason);return 1;}
template<class IO,class Clock>
int serve(Session<IO>& s,Clock now){
    for(int sig:{SIGINT,SIGTERM,SIGHUP,SIGPIPE})signal(sig,stop);
    string line,reason;
    const auto start=now();
    puts("READY");
    while(!stopped){
        pollfd pipe{STDIN_FILENO,POLLIN,0};
        int r=poll(&pipe,1,750);
        if(r<0||pipe.revents&(POLLHUP|POLLERR|POLLNVAL))break;
        if(!s.unchanged()){reason="CPU policy or AC source changed. Session ended.";break;}
        if(!s.held && now()-start>=15)break;
        if(s.deadline && now()>=s.deadline){
            if(!s.expire()){reason="Timed return failed.";break;}
            if(!s.held)break;
            printf("RETURN %d\n",s.held->slot);
        }
        if(!r)continue;
        char buf[512];auto n=read(STDIN_FILENO,buf,sizeof buf);
        if(n<=0)break;
        line.append(buf,n);
        if(line.size()>1024){reason="Oversized command.";break;}
        if(line.find('\n')==string::npos)continue;
        if(line=="STOP\n")break;
        auto prefix=s.device.ac+" "+Plan{0,s.expected}.encode()+"|";
        if(!line.starts_with(prefix)){
            reason="The policy or AC source changed during confirmation. Review again.";break;
        }
        auto req=Request::parse(line.substr(prefix.size(),line.size()-prefix.size()-1));
        line.clear();
        if(!req||!s.apply(*req,now())){reason="CPU change refused or readback failed.";break;}
        printf("ACTIVE %d %lld\n",s.held->slot,s.deadline);
    }
    if(!s.close())return fail("Restore incomplete or external limits detected. Check all CPU policies in Diagnostics.");
    if(!reason.empty())return fail(reason.c_str());
    puts("RESTORED");
    return 0;
}
} // namespace powerplan
