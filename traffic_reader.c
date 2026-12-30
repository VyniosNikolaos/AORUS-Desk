// SPDX-License-Identifier: GPL-3.0-only
// One local user's systemd subtree. The BPF object is embedded at build time.
#include <bpf/bpf.h>
#include <bpf/libbpf.h>
#include <linux/capability.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include "traffic.skel.h"

static double boot(void){
    struct timespec t;
    if(clock_gettime(CLOCK_BOOTTIME,&t))exit(1);
    return t.tv_sec+t.tv_nsec/1e9;
}
static int publish(int map,int overflow,double start){
    unsigned long long id,next,data[2];
    unsigned int zero=0,n=0;
    int fd=open(".next",O_WRONLY|O_NOFOLLOW|O_CREAT|O_TRUNC|O_CLOEXEC,0640);
    if(fd<0)return -1;
    FILE *f=fdopen(fd,"w");
    if(!f){close(fd);return -1;}
    fprintf(f,"{\"start\":%.6f,\"boot_s\":%.6f,\"groups\":[",start,boot());
    for(;;){
        if(bpf_map_get_next_key(map,n?&id:NULL,&next)){
            if(errno==ENOENT)break;
            goto bad;
        }
        id=next;
        if(++n>4096||bpf_map_lookup_elem(map,&id,data))goto bad;
        fprintf(f,"%s[%llu,%llu,%llu]",n>1?",":"",id,data[0],data[1]);
    }
    if(bpf_map_lookup_elem(overflow,&zero,data))goto bad;
    fprintf(f,"],\"overflow\":[%llu,%llu]}\n",data[0],data[1]);
    if(ferror(f))goto bad;
    if(fclose(f))return -1;
    return rename(".next","sample.json");
bad:
    fclose(f);return -1;
}
int main(int argc,char **argv){
    char path[256];
    if(argc!=2||!geteuid())return 2;
    char *end=NULL;
    unsigned long uid=strtoul(argv[1],&end,10);
    if(!uid||*end||uid>=4294967295UL)return 2;
    snprintf(path,sizeof(path),"/sys/fs/cgroup/user.slice/user-%lu.slice/user@%lu.service",uid,uid);
    int target=open(path,O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW|O_RDONLY);
    if(target<0)return 3;
    struct traffic *skel=traffic__open_and_load();
    if(!skel)return 4;
    // Link FDs are never pinned. Exiting on any failure also detaches the first hook.
    int rx=bpf_link_create(bpf_program__fd(skel->progs.desk_rx),target,BPF_CGROUP_INET_INGRESS,NULL);
    if(rx<0)return 5;
    int tx=bpf_link_create(bpf_program__fd(skel->progs.desk_tx),target,BPF_CGROUP_INET_EGRESS,NULL);
    if(tx<0)return 6;
    close(target);
    int map=bpf_map__fd(skel->maps.counters),overflow=bpf_map__fd(skel->maps.overflow);
    struct __user_cap_header_struct h={_LINUX_CAPABILITY_VERSION_3,0};
    struct __user_cap_data_struct caps[2]={{0}};
    snprintf(path,sizeof(path),"/run/aorus-desk-network-%lu",uid);
    if(prctl(PR_SET_NO_NEW_PRIVS,1,0,0,0)||syscall(SYS_capset,&h,caps)||chdir(path))return 7;
    double start=boot();
    while(!publish(map,overflow,start))sleep(1);
    return 8;
}
