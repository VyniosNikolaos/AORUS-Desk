// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <fstream>
#include <string>

namespace deskplatform {
inline std::string readId(const char* field){
    std::ifstream input(std::string("/sys/class/dmi/id/")+field);
    std::string result;
    std::getline(input,result);
    return result;
}
struct Board {
    std::string vendor,product,bios,date,ec;
    bool verified()const{
        return vendor=="GIGABYTE" && product=="AORUS 16X ASG" &&
               bios=="FF2" && date=="01/29/2026" && ec=="3.8";
    }
    bool family()const{
        if(vendor!="GIGABYTE")return false;
        for(auto name:{"AORUS 16X ASG","AORUS 16X AKG","AORUS 16X 9SG","AORUS 16X 9KG"})
            if(product==name)return true;
        return false;
    }
};
inline Board board(){
    return {readId("board_vendor"),readId("product_name"),readId("bios_version"),
            readId("bios_date"),readId("ec_firmware_release")};
}
inline bool hasDriver(){
    std::ifstream f("/sys/module/aorus_desk_sensors/version");
    std::string v;
    return board().verified() && (f>>v) && v=="2.1.1";
}
} // namespace deskplatform
