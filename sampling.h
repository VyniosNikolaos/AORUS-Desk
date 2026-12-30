// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "cooling.h"

class Sampling final {
    QString settingsFile,intervalFile;
    QMap<QString,QComboBox*> extra;
    QPushButton* trigger;
    QGridLayout* fields;
    int pos=0,effectiveMs=0;
    bool quiet=false,hidden=false,battery=false,recording=false;
    QCheckBox *background=new QCheckBox("Slow down in tray"),*unplugged=new QCheckBox("On battery too");
    cooling::Page* monitor=nullptr;
    QLabel* effective;
    void updateRate(){
        quiet=!recording&&((background->isChecked()&&hidden)||(unplugged->isChecked()&&battery));
        int ms=std::max(refreshMs(),quiet?2000:0);
        if(monitor&&ms!=effectiveMs)monitor->setRefresh(ms);
        effectiveMs=ms;
        auto t=QString::number(ms/1000.,'g',3)+" s";
        trigger->setText("Refresh   "+t+"   ▾");
        effective->setText((quiet?"Economy active":"Current rates")+QString("   ·   Desk ")+t+
            "   ·   Timeline "+QString::number(seconds("resources"))+" s");
    }
    void preset(int index){
        static const int rates[][9]={{1000,1,3,5,5,30,2,2,5},{2000,5,10,10,10,60,5,5,10},{200,1,2,2,1,10,1,1,5}};
        if(index<0||index>=3)return;
        desk->setCurrentIndex(desk->findData(rates[index][0]));
        int j=1;
        for(auto key:{"resources","io","groups","processes","filesystems","intel","rtx","gateway"}){
            auto box=extra.value(key);box->setCurrentIndex(box->findData(rates[index][j++]));
        }
        updateRate();
    }
    QComboBox* choice(QString caption,QString name,std::initializer_list<int> values,int divisor=1){
        auto heading=label(caption,10,textColor);
        auto box=new QComboBox;
        box->setAccessibleName(name);
        box->setMinimumWidth(94);
        for(int value:values)
            box->addItem(QString::number(double(value)/divisor,'g',3)+" s",value);
        heading->setBuddy(box);
        fields->addWidget(heading,pos,0);fields->addWidget(box,pos++,1);return box;
    }
    void category(QString key,QString heading,std::initializer_list<int> values,int initial){
        auto widget=choice(heading,heading+" interval",values);
        auto pref="resources/"+key;
        auto raw=QSettings(settingsFile,QSettings::IniFormat).value(pref,initial).toInt();
        widget->setCurrentIndex(widget->findData(widget->findData(raw)<0?initial:raw));
        extra[key]=widget;
        QObject::connect(widget,&QComboBox::currentIndexChanged,widget,
            [widget,pref,path=settingsFile,old=widget->currentData().toInt()]()mutable{
                QSettings file(path,QSettings::IniFormat);
                int n=widget->currentData().toInt();file.setValue(pref,n);file.sync();
                if(file.status()!=QSettings::NoError)failed(widget,old,"Could not save refresh interval.");
                else old=n;
            });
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
    QMenu *menu;
    Sampling(QHBoxLayout *layout,const QString& settings,const QString& interval)
        :settingsFile(settings),intervalFile(interval){
        trigger=button("Refresh");trigger->setAccessibleName("Refresh intervals");
        trigger->setStyleSheet("QPushButton::menu-indicator{width:0px;}");
        layout->addWidget(trigger);layout->addSpacing(6);
        menu=new QMenu(trigger);trigger->setMenu(menu);
        auto action=new QWidgetAction(menu);auto widget=new QWidget;
        action->setDefaultWidget(widget);menu->addAction(action);
        fields=new QGridLayout(widget);fields->setContentsMargins(17,12,17,14);
        fields->setHorizontalSpacing(25);fields->setVerticalSpacing(4);
        fields->addWidget(label("Refresh intervals",12,textColor,true),pos++,0,1,2);
        desk=choice("Desk sensors and recordings","Desk refresh interval",{200,500,1000,2000,5000},1000);
        desk->setToolTip("Live monitoring and recording interval. CPU power and DDR5 use independent readers.");
        hdd=choice("HDD temperatures","HDD temperature interval",{10,30,60});
        hdd->setToolTip("Minimum time between SMART checks per active WD drive. Idle drives are skipped. This also applies when Desk is closed.");
        const auto value=QSettings(settingsFile,QSettings::IniFormat).value("monitoring/refreshMs",1000).toInt();
        int index=desk->findData(value);
        desk->setCurrentIndex(index>=0?index:desk->findData(1000));
        trigger->setText("Refresh   "+desk->currentText()+"   ▾");
        QFile f(intervalFile);QByteArray bytes;
        if(f.open(QIODevice::ReadOnly))bytes=f.read(3);
        hdd->setCurrentIndex(hdd->findData(bytes=="10"?10:bytes=="60"?60:30));
        if(bytes.size()!=2 || !QFileInfo(f).isWritable()){
            hdd->setEnabled(false);
            hdd->setToolTip("The configurable WD reader needs to be installed to change this interval.");
        }
        QObject::connect(menu,&QMenu::aboutToShow,menu,[this]{
            QFile pref(intervalFile);
            const auto digits=pref.open(QIODevice::ReadOnly)?pref.read(3):QByteArray();
            const auto ok=(digits=="10"||digits=="30"||digits=="60")&&QFileInfo(pref).isWritable();
            hdd->setEnabled(ok);
            if(ok){
                QSignalBlocker block(hdd);
                hdd->setCurrentIndex(hdd->findData(digits.toInt()));
                hdd->setToolTip("Minimum seconds between SMART checks on an active WD drive.");
            }
        });
        category("resources","Resources and timeline",{1,2,5},1);
        category("io","Application disk I/O",{2,3,5,10},3);
        category("groups","ZRAM applications",{2,5,10,30},5);
        category("processes","Processes and TCP",{1,2,5,10},5);
        category("filesystems","Filesystem space",{10,30,60},30);
        category("intel","Intel GPU clients",{1,2,5},2);
        category("rtx","RTX · 30 s live mode",{1,2,5,10},2);
        category("gateway","Gateway ping · opt in",{5,10,30},5);
        auto row=new QHBoxLayout;fields->addLayout(row,pos++,0,1,2);
        int i=0;
        for(auto name:{"Everyday","Economy","Diagnose"}){
            auto pick=button(name);row->addWidget(pick);int index=i++;
            pick->setToolTip("Save the preset for all intervals except HDD temperatures. No power settings are changed.");
            QObject::connect(pick,&QPushButton::clicked,widget,[this,index]{preset(index);});
        }
        auto toggles=new QHBoxLayout;fields->addLayout(toggles,pos++,0,1,2);
        for(auto box:{background,unplugged}){
            toggles->addWidget(box);
            QString path=box==background?"monitoring/trayEconomy":"monitoring/batteryEconomy";
            box->setChecked(QSettings(settingsFile,QSettings::IniFormat).value(path,box==background).toBool());
            box->setToolTip("At least 2 s between sensor checks, 5 s for Resources and 10 s for attribution. Recordings and trials keep foreground rates.");
            QObject::connect(box,&QCheckBox::clicked,widget,[this,box,path](bool on){
                QSettings f(settingsFile,QSettings::IniFormat);f.setValue(path,on);f.sync();
                if(f.status()!=QSettings::NoError){box->setChecked(!on);QMessageBox::warning(box,"Refresh","Could not save this option.");}
                updateRate();
            });
        }
        effective=label("",9,muted);fields->addWidget(effective,pos++,0,1,2);
        QObject::connect(menu,&QMenu::aboutToShow,widget,[this]{updateRate();});
        QObject::connect(extra.value("resources"),&QComboBox::currentIndexChanged,widget,[this]{updateRate();});
        updateRate();
        fields->addWidget(label("Choosing an interval does not start a GPU or ping test.",9,muted),pos++,0,1,2);
    }
    void context(bool inTray,bool onBattery,bool active){
        if(inTray==hidden&&onBattery==battery&&active==recording)return;
        hidden=inTray;battery=onBattery;recording=active;updateRate();
    }
    int seconds(QString key)const{
        auto value=extra.contains(key)?extra[key]->currentData().toInt():1;
        if(!quiet)return value;
        return std::max(value,key=="filesystems"?60:key=="processes"||key=="groups"||key=="io"||key=="gateway"?10:5);
    }
    void connectTo(cooling::Page *page){
        monitor=page;
        QObject::connect(desk,&QComboBox::currentIndexChanged,page,[this,page,old=refreshMs()]()mutable{
            const int ms=refreshMs();
            QSettings file(settingsFile,QSettings::IniFormat);
            file.setValue("monitoring/refreshMs",ms);file.sync();
            if(file.status()!=QSettings::NoError){
                failed(desk,old,"Could not write Desk's monitoring preference.");return;
            }
            updateRate();old=ms;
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
