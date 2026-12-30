// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "cooling.h"

// Desk stores its own display rate. The restricted reader reads only a fixed
// two-digit interval in a separately installed, group-writable file.
class Sampling final {
    QString settingsFile,intervalFile;
    static QComboBox* choice(QHBoxLayout *layout,QString caption,QString name,
                             std::initializer_list<int> values,int divisor){
        auto heading=label(caption,10,muted);
        auto box=new QComboBox;
        box->setAccessibleName(name);
        box->setStyleSheet("QComboBox {padding:5px 7px;font-size:10pt;}");
        box->setMinimumWidth(84);
        for(int value:values)
            box->addItem(QString::number(double(value)/divisor,'g',2)+" s",value);
        heading->setBuddy(box);
        layout->addWidget(heading);layout->addWidget(box);
        return box;
    }
    bool writeHdd(int seconds)const{
        if(seconds!=10 && seconds!=30 && seconds!=60)return false;
        QFile file(intervalFile);
        if(!file.open(QIODevice::ReadWrite|QIODevice::ExistingOnly) || file.size()!=2)return false;
        const auto digits=QByteArray::number(seconds);
        return file.write(digits)==2 && file.flush() && file.seek(0) && file.read(3)==digits;
    }
    static void failed(QComboBox *box,int oldValue,QString message){
        QSignalBlocker block(box);
        box->setCurrentIndex(box->findData(oldValue));
        QMessageBox::warning(box,"Could not save interval",message);
    }
public:
    QComboBox *desk,*hdd;
    Sampling(QHBoxLayout *layout,const QString& settings,const QString& interval)
        :settingsFile(settings),intervalFile(interval){
        desk=choice(layout,"Refresh","Desk refresh interval",{200,500,1000,2000,5000},1000);
        desk->setToolTip("Live monitoring and recording interval. CPU power and DDR5 use independent readers.");
        layout->addSpacing(10);
        hdd=choice(layout,"HDDs","HDD temperature interval",{10,30,60},1);
        hdd->setToolTip("Minimum time between SMART checks per active WD drive. Idle drives are skipped. This also applies when Desk is closed.");
        layout->addSpacing(15);
        const auto value=QSettings(settingsFile,QSettings::IniFormat).value("monitoring/refreshMs",1000).toInt();
        int index=desk->findData(value);
        desk->setCurrentIndex(index>=0?index:desk->findData(1000));
        QFile f(intervalFile);
        QByteArray bytes;
        if(f.open(QIODevice::ReadOnly))bytes=f.read(3);
        hdd->setCurrentIndex(hdd->findData(bytes=="10"?10:bytes=="60"?60:30));
        if(bytes.size()!=2 || !QFileInfo(f).isWritable()){
            hdd->setEnabled(false);
            hdd->setToolTip("The configurable WD reader needs to be installed to change this interval.");
        }
    }
    void connectTo(cooling::Page *page){
        QObject::connect(desk,&QComboBox::currentIndexChanged,page,[this,page,old=refreshMs()]()mutable{
            const int ms=refreshMs();
            QSettings file(settingsFile,QSettings::IniFormat);
            file.setValue("monitoring/refreshMs",ms);file.sync();
            if(file.status()!=QSettings::NoError){
                failed(desk,old,"Could not write Desk's monitoring preference.");return;
            }
            page->setRefresh(ms);old=ms;
        });
        QObject::connect(hdd,&QComboBox::currentIndexChanged,page,[this,old=hdd->currentData().toInt()]()mutable{
            const auto seconds=hdd->currentData().toInt();
            if(!writeHdd(seconds)){
                failed(hdd,old,"The HDD preference is unavailable. Check the installed WD reader.");return;
            }
            old=seconds;
        });
    }
    int refreshMs()const{return desk->currentData().toInt();}
};
