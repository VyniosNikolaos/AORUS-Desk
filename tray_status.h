// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtCore>

namespace deskTray {
struct Reference {
    QString text;
    bool attention=false;
};
struct Display {
    QString readings,thermal,reference;
    QString tooltip()const{
        QStringList lines{"AORUS Desk",readings};
        if(!thermal.isEmpty())lines<<thermal;
        if(!reference.isEmpty())lines<<reference;
        return lines.join('\n');
    }
};
inline Display format(const QJsonObject& s,bool stale,const QString& readings,const QString& thermal,
                      const QString& gpu,const Reference& reference){
    Display result;
    const bool current=!stale&&!s["gap"].toBool()&&
        (s["new_events"].toInteger()>0||s["throttle_ms"].toInteger()>0);
    if(stale)result.readings="⚠  Sensor readings stale";
    else if(!s["thermal"]["package_c"].isDouble())result.readings="⚠  CPU temperature unavailable";
    else result.readings=readings;
    if(!stale){
        result.thermal=(current?QString("⚠  Thermal limiting last interval   ·   "):QString())+
            thermal+"   ·   RTX "+gpu;
    }
    if(!reference.text.isEmpty())
        result.reference=(reference.attention?QString("⚠  "):QString("ⓘ  "))+"Fan reference   ·   "+reference.text;
    return result;
}
} // namespace deskTray
