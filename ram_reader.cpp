// SPDX-License-Identifier: GPL-3.0-only
// AORUS 16X ASG, FF2. Read two known JEDEC SPD5118 thermometers.
// Only used if the kernel has recognized an SPD5118 but did not bind it.
// No adapter scans, forced claims, register writes or caller-supplied requests.
#include <linux/i2c.h>
#include <linux/i2c-dev.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <fcntl.h>
#include <unistd.h>
#include <ctime>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include "desk_platform.h"
#include <cmath>
#include <fstream>
#include <string>
#include <optional>

using std::string;
constexpr int bus=3;  // already opened read-only by systemd
static const string root="/sys/bus/i2c/devices/";
static string line(const string &path){
    std::ifstream in(path);string s;
    if(!std::getline(in,s))return {};
    return s;
}
static bool board(){
    return line("/sys/class/dmi/id/board_vendor")=="GIGABYTE" &&
        deskplatform::board().verified() &&
        line(root+"i2c-1/name")=="SMBus I801 adapter at 0000:00:1f.4";
}
static int readReg(unsigned char reg,bool word){
    i2c_smbus_data data{};
    i2c_smbus_ioctl_data request{};
    request.read_write=I2C_SMBUS_READ;
    request.command=reg;
    request.size=word?I2C_SMBUS_WORD_DATA:I2C_SMBUS_BYTE_DATA;
    request.data=&data;
    if(ioctl(bus,I2C_SMBUS,&request)<0)return -1;
    return word?data.word:data.byte;
}
static std::optional<double> decode(int reg){
    if(reg<0)return {};
    int v=(reg>>2)&0x7ff;
    if(v&0x400)v-=2048;
    if(v< -160 || v>500)return {};
    return v*0.25;
}
static std::optional<double> temperature(int addr){
    if(addr!=0x50 && addr!=0x52)return {};
    const auto path=root+(addr==0x50?"1-0050/":"1-0052/");
    if(line(path+"name")!="spd5118" || access((path+"driver").c_str(),F_OK)==0)return {};
    if(ioctl(bus,I2C_SLAVE,addr)<0 || readReg(0x00,true)!=0x1851)return {};
    const int cap=readReg(0x05,false), config=readReg(0x1a,false);
    if(cap<0 || !(cap&2) || config<0 || (config&1))return {};
    return decode(readReg(0x31,true));
}
int main(int argc,char **argv){
    if(argc==2 && !strcmp(argv[1],"--test"))
        return !(decode(708)==44.25 && decode(720)==45.0 && !decode(-1) &&
                 decode(0x1ffc)==-0.25 && !decode(0xffc));
    struct stat s{};
    if(argc!=1 || !geteuid() || fstat(bus,&s) || !S_ISCHR(s.st_mode) ||
       major(s.st_rdev)!=89 || minor(s.st_rdev)!=1 ||
       (fcntl(bus,F_GETFL)&O_ACCMODE)!=O_RDONLY || !board())return 2;
    for(;;){
        timespec t{};if(clock_gettime(CLOCK_BOOTTIME,&t))return 3;
        const auto first=temperature(0x50),second=temperature(0x52);
        FILE* file=fopen(".next","we");if(!file)return 4;
        fprintf(file,"{\"boot_s\":%.6f",t.tv_sec+t.tv_nsec/1e9);
        if(first)fprintf(file,",\"1-0050\":%.2f",*first);
        if(second)fprintf(file,",\"1-0052\":%.2f",*second);
        fputs("}\n",file);
        if(fclose(file) || rename(".next","sample.json"))return 5;
        sleep(2);
    }
}
