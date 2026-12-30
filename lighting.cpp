// SPDX-License-Identifier: GPL-3.0-only
// Narrow HID feature access for this AORUS 16X ASG only. No raw device or report arguments.
#include "desk_platform.h"
#include <linux/hidraw.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <sys/file.h>
#include <unistd.h>
#include <fcntl.h>
#include <grp.h>
#include <pwd.h>
#include <array>
#include <algorithm>
#include <string>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <cstring>
#include <cerrno>
#include <vector>
#include <charconv>
#include <poll.h>
using Frame = std::array<unsigned char,9>;
static constexpr unsigned char desc[]={0x06,1,0xff,9,1,0xa1,1,0x15,0,0x26,0xff,0,0x75,8,0x95,0x40,9,0x20,0x81,2,9,0x21,0x91,2,9,0x22,0x95,8,0xb1,2,0xc0};
static void require(bool ok,const char* s){if(!ok) throw std::runtime_error(s);}
static std::string firstline(const std::string &path){
    std::ifstream f(path); std::string s; std::getline(f,s); return s;
}
static int device(bool kb){
    const int pid=kb?0x8005:0x8012;
    const char* port=kb?"usb-0000:00:14.0-6/input3":"usb-0000:00:14.0-5/input3";
    for(int i=0;i<128;i++){
        std::string node="hidraw"+std::to_string(i);
        std::string sys="/sys/class/hidraw/"+node+"/device/../";
        if(firstline(sys+"bInterfaceNumber")!="03" || firstline(sys+"../idVendor")!="0414"
           || firstline(sys+"../idProduct")!=(kb?"8005":"8012")) continue;
        int fd=open(("/dev/"+node).c_str(),O_RDWR|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);
        if(fd<0) throw std::runtime_error(std::string("Lighting interface: ")+strerror(errno));
        hidraw_devinfo info{}; hidraw_report_descriptor report{}; int sz=0; char phys[256]={};
        require(ioctl(fd,HIDIOCGRAWINFO,&info)==0 && info.bustype==BUS_USB && info.vendor==0x414
            && (unsigned short)info.product==pid && ioctl(fd,HIDIOCGRAWPHYS(255),phys)>0
            && !strcmp(phys,port),"Unexpected lighting controller. Stopped.");
        require(ioctl(fd,HIDIOCGRDESCSIZE,&sz)==0 && sz==int(sizeof(desc)),"Unexpected HID report size.");
        report.size=sz;
        require(ioctl(fd,HIDIOCGRDESC,&report)==0 && report.size==sizeof(desc)
                && !memcmp(report.value,desc,sizeof(desc)),"Unexpected HID lighting interface.");
        require(flock(fd,LOCK_EX|LOCK_NB)==0,"Lighting is already in use.");
        return fd;
    }
    throw std::runtime_error(kb?"Keyboard lighting device unavailable.":"Exterior lighting device unavailable.");
}
static void unprivileged(){
    if(geteuid()==0){
        const char* uid=getenv("PKEXEC_UID");
        require(uid!=nullptr,"Use the desktop authorization prompt.");
        uid_t u=0;
        auto r=std::from_chars(uid,uid+strlen(uid),u);
        require(r.ec==std::errc{} && !*r.ptr && u>=1000,"Invalid caller.");
        auto *pw=getpwuid(u);
        require(pw && pw->pw_gid!=0,"Missing caller.");
        gid_t g=pw->pw_gid;
        require(!setgroups(0,nullptr) && !setresgid(g,g,g) && !setresuid(u,u,u),"Could not release privileges.");
    }
    require(geteuid()!=0 && !prctl(PR_SET_NO_NEW_PRIVS,1,0,0,0) && !prctl(PR_SET_DUMPABLE,0),"Could not restrict lighting helper.");
}
static Frame frame(int code,int selector,int a=0,int b=0,int c=0,int d=0,int e=0){
    Frame v{}; v[1]=code;v[2]=selector;v[3]=a;v[4]=b;v[5]=c;v[6]=d;v[7]=e;
    v[8]=255;for(int j=1;j<=7;++j) v[8]-=v[j]; return v;
}
static void sendFeature(int fd,Frame v){
    int n=ioctl(fd,HIDIOCSFEATURE(9),v.data());
    if(n!=8 && n!=9) throw std::runtime_error(n<0?std::string("Lighting request: ")+strerror(errno):"Short lighting request.");
}
static Frame query(int fd,int selector){
    sendFeature(fd,frame(0x88,selector));usleep(12000);
    Frame r{},raw{};
    int n=ioctl(fd,HIDIOCGFEATURE(9),raw.data());
    if(n<0)throw std::runtime_error(std::string("Lighting response: ")+strerror(errno));
    if(n>=8 && raw[0]==0x88) std::copy_n(raw.begin(),8,r.begin()+1);
    else if(n==9 && raw[0]==0 && raw[1]==0x88) r=raw;
    else throw std::runtime_error("Unrecognized lighting response. No adjustment made.");
    usleep(65000);return r;
}
static void printState(int keyboard,int bar){
    std::array<Frame,5> rows{query(keyboard,2),query(bar,0),query(keyboard,3),query(keyboard,4),query(keyboard,5)};
    std::cout<<"[";
    for(size_t n=0;n<rows.size();n++){
        if(n)std::cout<<",";
        std::cout<<"[";
        for(int i=2;i<=7;i++){ if(i!=2)std::cout<<",";std::cout<<int(rows[n][i]); }
        std::cout<<"]";
    }
    std::cout<<"]"<<std::endl;
}
// Public inputs express lighting choices, never arbitrary HID packets.
struct Job {bool keyboard;std::vector<Frame> packets;};
static Job plan(const std::string& line){
    std::istringstream input(line);
    std::string name;input>>name;
    int a[10]{};
    auto values=[&](int count){
        for(int i=0;i<count;i++) require(bool(input>>a[i]),"Invalid value.");
        std::string suffix;require(!(input>>suffix),"Unexpected extra argument.");
    };
    if(name=="zones"){
        values(10);
        require(a[0]>=0 && a[0]<=50,"Invalid brightness.");
        for(int j=1;j<10;j++)require(a[j]>=0 && a[j]<=255,"Invalid zone colour.");
        // The OEM enables zone colours from an unlit static base.
        Job j{true,{frame(8,0,1,5,0,1,1)}};
        for(int i=0;i<3;i++)
            j.packets.push_back(frame(8,3+i,a[1+3*i],a[2+3*i],a[3+3*i],a[0],0));
        return j;
    }
    require(name=="keyboard" || name=="exterior","Unknown control.");
    values(4);
    require(a[0]>=1 && a[0]<=7 && a[1]>=1 && a[1]<=10 && a[2]>=0 && a[2]<=50
            && a[3]>=1 && a[3]<=7,"Invalid effect, speed, brightness or colour.");
    return {name=="keyboard",{frame(8,0,a[0],a[1],a[2],a[3],1)}};
}
static int selftest(){
    auto example=plan("exterior 1 1 25 2");
    require(!example.keyboard && example.packets.size()==1 &&
        example.packets[0]==Frame{0,8,0,1,1,25,2,1,217},"Unexpected lamp command.");
    auto zone=plan("zones 32 0 0 255 255 255 255 255 0 0");
    require(zone.keyboard && zone.packets.size()==4 && zone.packets[3][2]==5 && zone.packets[1][5]==255,"Zone order.");
    for(auto& packet:zone.packets){
        unsigned int sum=0;for(auto b:packet) sum+=b;
        require((sum&255)==255 && packet[1]==8,"Lighting checksum.");
    }
    for(std::string bad:{"keyboard 1 1 51 3","exterior 11 2 50 1","keyboard 1 2 1 0","zones 1 255 1","raw 8","keyboard 1 1 34 1 xx","zones 1 0 0 0 -1 0 0 1 2 3"}){
        bool failed=false;try{(void)plan(bad);}catch(std::runtime_error&){failed=true;}
        require(failed,"Unsafe lighting input accepted.");
    }
    std::cout<<"Command and range checks passed."<<std::endl;return 0;
}
static void session(int kb,int bar){
    for(;;){
        pollfd p={STDIN_FILENO,POLLIN,0};
        if(poll(&p,1,900000)<=0 || !(p.revents&POLLIN))return;
        char buf[128]{};
        if(!std::cin.getline(buf,sizeof(buf)) || !strcmp(buf,"exit"))return;
        if(strcmp(buf,"read")){
            const auto job=plan(buf);
            int fd=job.keyboard?kb:bar;
            (void)query(fd,job.keyboard?2:0);
            for(const auto& packet:job.packets){sendFeature(fd,packet);usleep(90000);}
            usleep(170000);
        }
        printState(kb,bar);
    }
}
int main(int argc,char** argv){
    try{
        if(argc==2 && !strcmp(argv[1],"--test"))return selftest();
        require(argc==2 && (!strcmp(argv[1],"--read") || !strcmp(argv[1],"--session")),"Use --read or --session.");
        require(deskplatform::board().verified() && firstline("/sys/class/dmi/id/sys_vendor")=="GIGABYTE" &&
                firstline("/sys/class/dmi/id/product_name")=="AORUS 16X ASG","Unexpected laptop.");
        int kb=device(true), bar=device(false);
        unprivileged();
        printState(kb,bar);
        if(!strcmp(argv[1],"--session")) session(kb,bar);
        close(kb);close(bar);
        return 0;
    } catch (const std::exception& e){std::cerr<<e.what()<<std::endl;return 1;}
}
