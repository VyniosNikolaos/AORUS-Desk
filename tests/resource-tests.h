// SPDX-License-Identifier: GPL-3.0-only
#pragma once
namespace insights {
struct ResourceTests{
    static void expect(bool ok,const char* why){if(!ok)qFatal("Resources failed: %s",why);}
    static void run(QWidget& window,Resources& r,Sampling& settings){
        SampleWindow bucket;
        Obj a{{"boot_s",30},{"throttle_ms",2},{"swap_in_mib_s",4},{"package_w",80}};
        bucket.push(a);bucket.push(a);a["boot_s"]=31;a["package_w"]=7;bucket.push(a);
        auto peaks=bucket.take();
        expect(peaks["throttle"]==4&&peaks["peak_watts"]==80&&peaks["sensor_n"]==2,"fast peaks and no duplicate");
        bucket.push(a);expect(bucket.take().isEmpty(),"old sample cannot repeat a thermal hit");
        bucket.push(Obj{{"boot_s",35},{"gap",true}});expect(bucket.take().isEmpty(),"gap resets peaks");
        r.select("cpu");r.view->setCurrentIndex(3);
        r.receive(Obj{{"page","cpu"},{"t",1},{"point",Obj{{"t",1}}},{"limits",Obj{{"hz",2},{"n",42},
            {"rows",Arr{Obj{{"name","PL1 sustained"},{"active","No"},{"history","Seen"},{"hits",0},{"share",0}}}}}}});
        expect(r.table->rowCount()==1&&r.table->item(0,2)->text()=="Seen","limit history separate from latest");
        r.history={};r.select("timeline");
        Arr windowRows{Obj{{"t",1},{"io",3},{"ram",28}},Obj{{"t",10},{"io",18},{"ram",22},{"watts",44}},
                       Obj{{"t",11},{"io",81},{"gap",true}},Obj{{"t",13},{"ram",19},{"peak_watts",53}},
                       Obj{{"t",16},{"io",2},{"ram",27}},Obj{{"t",41},{"io",99}}};
        const IncidentReport report(windowRows,10);
        expect(report.values[0]["io"]==3&&report.values[1]["io"]==18&&report.values[2]["io"]==2,"incident comparison windows");
        expect(report.values[1]["ram"]==19&&report.values[1]["peak_watts"]==53&&report.gaps==1&&
               report.coverage.value("ram")==4&&!report.values[1].contains("gpu_pct"),"minimum, peak, gap and missing values");
        {
            DeskComponents dialog(&window,false);
            dialog.render(Arr{Obj{{"name","CPU performance limits"},{"state","Active"},{"owner","External"},{"age",.1}},
                              Obj{{"name","Extended energy"},{"state","Partial"},{"detail","PSys below package"}}});
            dialog.show();QCoreApplication::processEvents();dialog.table->selectRow(1);
            expect(dialog.table->rowCount()==2&&dialog.details->text().contains("PSys"),"component detail and status");
            dialog.grab().save("resource-components.png");dialog.close();
        }
        {
            DeskComponents dialog(&window,false);
            dialog.render(Arr{Obj{{"key","network"},{"state","Available"},{"owner","Absent"}}});
            dialog.table->item(0,0)->setCheckState(Qt::Checked);
            expect(dialog.checked.contains("network"),"pick an eligible component");
            dialog.render(Arr{Obj{{"key","network"},{"state","Active"},{"owner","External"}}});
            expect(dialog.checked.isEmpty()&&!dialog.apply->isEnabled(),"never replace external components");
        }
        {
            DeskComponents dialog(&window,false);
            dialog.render(Arr{Obj{{"key","network"},{"state","Active"},{"owner","Managed"},{"upgrade",true}}});
            dialog.action->setCurrentIndex(dialog.action->findData("update"));
            dialog.table->item(0,0)->setCheckState(Qt::Checked);
            expect(dialog.checked.contains("network"),"update registered version");
            dialog.action->setCurrentIndex(dialog.action->findData("remove"));
            expect(dialog.checked.isEmpty(),"never reuse consent across operations");
            dialog.render(Arr{Obj{{"key","network"},{"state","Recovery"},{"owner","Pending"}}});
            expect(!dialog.table->item(0,0)->flags().testFlag(Qt::ItemIsUserCheckable),"pending operation blocks removal");
            dialog.action->setCurrentIndex(dialog.action->findData("recover"));
            expect(dialog.table->item(0,0)->flags().testFlag(Qt::ItemIsUserCheckable),"recover interrupted transaction");
        }
        {
            DeskComponents dialog(&window,false);
            dialog.render(Arr{
                Obj{{"key","limits"},{"name","CPU performance limits"},{"state","Active"},{"owner","External"}},
                Obj{{"key","energy"},{"name","Extended energy"},{"state","Partial"},{"detail","PSys below package"}},
                Obj{{"key","network"},{"name","Application IP totals"},{"state","Available"},{"owner","Absent"}},
                Obj{{"key","ram"},{"name","DDR5 temperatures"},{"state","Active"},{"owner","Kernel"}},
                Obj{{"key","hdd"},{"name","External WD drives"},{"state","Active"},{"detail","1 reporting · 1 idle · 45 °C"},{"owner","Managed"}},
                Obj{{"key","sensors"},{"name","Fan tachometers"},{"state","Available"},{"owner","DKMS"}}});
            Arr demo;
            for(QJsonValue row:dialog.rows){
                auto d=row.toObject();
                d["version"]=d["key"]=="sensors"?"2.1.1":"4.5.1";
                d["owner"]=d["owner"].toString("Managed");
                d["error"]="success";d["restarts"]="0";
                d["unit"]="aorus-desk-"+d["key"].toString()+".service";
                if(d["state"]!="Available"){
                    d["age"]=1.2;d["cpu"]="0.01%";d["ram"]="1.5 MiB";d["startup"]="enabled";
                }else{d["cpu"]="—";d["ram"]="—";d["startup"]="disabled";}
                if(d["key"]=="sensors"){
                    d["access"]="Verified DKMS module · read-only RPM · separate driver package";
                    d["detail"]="Verify and start fan monitoring for this boot only.";
                }
                demo.append(d);
            }
            dialog.render(demo);
            dialog.action->setCurrentIndex(dialog.action->findData("activate"));
            dialog.show();QCoreApplication::processEvents();dialog.table->selectRow(5);
            expect(dialog.table->item(5,0)->flags().testFlag(Qt::ItemIsUserCheckable)&&
                !dialog.table->item(3,0)->flags().testFlag(Qt::ItemIsUserCheckable),"driver activation isolated");
            expect(dialog.table->item(4,1)->foreground().color()==QColor(teal)&&
                   dialog.table->item(4,0)->text().contains("1 idle"),"idle disk is healthy and green");
            dialog.grab().save("resource-hardware.png");dialog.close();
        }
        {
            DeskComponents dialog(&window,false,[](double stamp){
                return stamp==90?QString("Unreliable · flat signal"):QString("Plausible · AC estimate");
            });
            Obj energy{{"key","energy"},{"state","Partial"},{"detail","Partial · Package · PSys Checking · 1 samples"},{"stamp",90}};
            dialog.render(Arr{energy});
            expect(dialog.details->text().contains("flat signal")&&dialog.table->item(0,1)->text()=="Partial","screened PSys status");
            energy["stamp"]=92;dialog.render(Arr{energy});
            expect(dialog.table->item(0,1)->text()=="Active","screened PSys accepted");
            dialog.render(Arr{});
            expect(dialog.table->rowCount()==0&&!dialog.apply->isEnabled(),"clear stale service actions on failed scan");
        }
        ProcessHistory processes;
        processes.append(1,Arr{Obj{{"pid",42},{"start","20"},{"name","Original"},{"rss",32}}});
        processes.append(2,Arr{Obj{{"pid",42},{"start","21"},{"name","Reused"},{"rss",400}}});
        auto original=processes.selected(Arr{Obj{{"t",1}},Obj{{"t",2}}},"42/20");
        expect(original.size()==1&&original.first()["processes"].toArray().first()["rss"]==32,"history isolates PID reuse");
        QTemporaryDir tmp;
        auto path=tmp.path()+"/events.json";
        {
            Incidents events;
            for(int t=0;t<150;t++)events.append(Obj{{"t",t},{"clock","12:00:00"},{"device","secret-name"},{"traffic",Arr{Obj{{"name","private-ip"}}}},
                {"apps",Arr{Obj{{"name","private-app"}}}}},(t==95||t==96)?Arr{"I/O stall"}:Arr{});
            auto rows=events.find(1).value("points").toArray();
            expect(events.events.size()==1&&rows.size()==91&&rows.first()["t"]==35&&rows.last()["t"]==125,"event bounds");
            events.append(Obj{{"t",150}},Arr{},2);
            expect(events.events.size()==3,"manual captures always accepted");
            for(int i=151;i<200;++i)events.append(Obj{{"t",i},{"clock","12:01:00"},{"device","secret-name"},{"traffic",Arr{Obj{{"name","private-ip"}}}},
                {"apps",Arr{Obj{{"name","private-app"}}}}},Arr{},1);
            expect(events.events.size()==40&&!QFile::exists(path),"bounded RAM default");
            expect(events.archive(path,true),"archive opt-in");
        }
        {
            QFile saved(path);expect(saved.open(QIODevice::ReadOnly),"archive saved on exit");
            auto bytes=saved.readAll();saved.close();
            expect(!bytes.contains("secret-name")&&!bytes.contains("private-app")&&!bytes.contains("private-ip"),"archive redaction");
            expect(!(saved.permissions()&(QFile::ReadGroup|QFile::ReadOther)),"archive permissions");
            Incidents events;
            expect(events.archive(path,true)&&events.events.size()==40,"archive restored");
            events.append(Obj{{"t",159}},Arr{"Manual capture"});
            expect(events.events.first()["archived"].toBool(),"old boot sealed");
            expect(events.archive(path,false)&&events.erase(path)&&!QFile::exists(path),"explicit clear");
        }
        r.submitted=Obj{{"model","AORUS 16X ASG"},{"gpu_runtime_after","suspended"},{"load_pct",21},
                        {"zram",Obj{{"ram_gib",4.56},{"saved_gib",10.92}}}};
        Obj sample{{"t",42},{"span",1},{"point",Obj{{"clock","12:20:30"},{"t",42},{"io",23.7},{"memory",.1},{"cpu",1.3},
                      {"lag",3},{"device","sdb"},{"busy",94},{"latency",26},{"profile","Work"}}},
                   {"triggers",Arr{"I/O stall"}},
                   {"mem",Obj{{"MemAvailable",57.88},{"Dirty",.12},{"Writeback",.005},{"pgmajfault_s",128}}},
                   {"psi",Obj{{"io_full_10",23.7},{"memory_full_10",.1},{"cpu_some_10",1.3}}},
                   {"battery",Obj{{"percent",60},{"health",90},{"status","Charging"},{"watts",20}}},
                   {"processes",Arr{Obj{{"name","Browser"},{"pid",100},{"cpu",17},{"rss",541},{"state","S"}},
                                     Obj{{"name","Compiler"},{"pid",90},{"cpu",152},{"rss",2276},{"state","R"}}}},
                   {"drives",Arr{Obj{{"name","sdb"},{"r_ms",26},{"w_ms",11},{"busy",94},{"queue",3},
                             {"r_iops",105},{"w_iops",8},{"depth",1.9}}}}};
        Arr cores;
        for(int i=0;i<32;i++)cores<<Obj{{"id",i},{"core",i/2},{"kind",i<16?"P":"E"},{"load",i*3},{"avg",1100+i*15},{"limit",i>=8&&i<=11?2200:4000}};
        sample["cpu"]=Obj{{"cores",cores},{"P_load",35},{"E_load",12},{"ctxt",24500},{"intr",9100}};
        r.graphics=Obj{{"used",1600},{"total",8192},{"reserved",200},{"free",6392},{"gpu",22},{"memory",4},
                       {"temp",52},{"graphics_clock",1250},{"watts",25},{"limit",85},{"model","Example GPU"},{"state","P2"}};
        r.peak=1600;r.probeAt=bootSeconds();
        for(int i=0;i<42;i++)r.history<<Obj{{"t",i},{"clock","12:19:48"},{"io",i<29?3+i%5:30+i%7}};
        for(auto page:r.pages){
            r.select(page);sample["page"]=page;r.receive(sample);
            QCoreApplication::sendPostedEvents(nullptr,QEvent::LayoutRequest);
            expect(r.stamp->text().startsWith("Live"),"visible sample");
            expect(r.gpu.state()==QProcess::NotRunning,"no automatic RTX probe");
            if(page=="cpu")expect(r.table->rowCount()==32,"per-thread display");
            if(page=="processes"){
                expect(r.proxy.index(0,0).data().toString()=="Compiler","numeric sorting");
                r.filter->setText("Browser");expect(r.proxy.rowCount()==1&&r.proxy.index(0,0).data().toString()=="Browser","filter rows");r.filter->clear();
            }
            window.grab().save("resource-"+page+".png");
            for(int i=1;i<r.view->count();i++)r.view->setCurrentIndex(i);
            if(page=="cpu"){
                r.view->setCurrentIndex(r.view->findText("Core map"));
                QCoreApplication::sendPostedEvents(nullptr,QEvent::LayoutRequest);
                expect(r.coreMap->isVisible(),"core map");window.grab().save("resource-map.png");
            }
            r.hold->click();expect(r.paused,"hold");r.hold->click();
        }
        r.select("timeline");sample["page"]="timeline";r.receive(sample);
        timespec ts{};clock_gettime(CLOCK_MONOTONIC,&ts);
        r.lagAt=ts.tv_sec+ts.tv_nsec/1e9-16;r.previousBoot=bootSeconds()-16;r.check();
        expect(r.maxLag>15000&&!r.resumed,"long UI delay kept");
        r.maxLag=0;r.previousBoot=bootSeconds()-20;r.check();
        expect(r.resumed&&r.maxLag<1000,"suspend separate from lag");
        r.table->cellClicked(0,0);expect(r.eventId==1,"event selection");
        expect(r.stamp->text().startsWith("Capturing"),"selected timestamp");
        QTimer::singleShot(0,&window,[]{
            auto dlg=qobject_cast<QDialog*>(QApplication::activeModalWidget());
            expect(dlg&&dlg->windowTitle()=="Incident analysis","analysis dialog");
            dlg->grab().save("resource-analysis.png");dlg->accept();
        });
        r.explain->click();
        r.readerFailed();expect(r.eventId==1&&!r.incidents.find(1).isEmpty(),"reader restart retains selection");
        r.mark->click();r.mark->click();r.receive(sample);
        expect(r.incidents.events.size()==4&&r.manual==0,"queued manual captures");
        QTimer::singleShot(40,[]{
            if(auto d=qobject_cast<QDialog*>(QApplication::activeModalWidget())){
                d->grab().save("resource-inspect.png");d->accept();
            }
        });
        r.details->click();
        r.reset->click();expect(r.eventId==-1,"live return");
        expect(settings.seconds("groups")==5&&settings.seconds("resources")==1&&settings.seconds("rtx")==2,"category defaults");
        QWidget fixture;
        Sampling isolated(new QHBoxLayout(&fixture),tmp.path()+"/isolated.ini",tmp.path()+"/unavailable");
        auto presets=isolated.menu->findChildren<QPushButton*>();
        for(auto name:{"Diagnose","Economy","Everyday"})for(auto b:presets)if(b->text()==name){
            b->click();expect(isolated.hdd->currentData()==30,"preset leaves HDD independent");
            expect(isolated.refreshMs()==(b->text()=="Diagnose"?200:b->text()=="Economy"?2000:1000),"preset sensors");
        }
        isolated.context(true,false,false);
        expect(isolated.seconds("resources")==5&&isolated.seconds("io")==10,"tray economy");
        isolated.context(true,false,true);
        expect(isolated.seconds("resources")==1&&isolated.seconds("io")==3,"trial foreground rates");
        isolated.context(false,false,false);
        auto combos=settings.menu->findChildren<QComboBox*>();
        auto settingsBox=combos.at(2);
        settingsBox->setCurrentIndex(1);
        expect(settings.seconds("resources")==2 && settings.refreshMs()==1000,"independent interval choice");
        settingsBox->setCurrentIndex(0);
        settings.menu->ensurePolished();settings.menu->adjustSize();settings.menu->grab().save("resource-menu.png");
        expect(settings.menu->findChildren<QComboBox*>().size()==10,"one menu with ten settings");
        powerplan::Summary stats;stats.append(Obj{{"package_w",36.0},{"cores_w",18},{"igpu_w",9},{"psys_raw_w",1.3}},2.0);
        expect(std::abs(stats.data().value("cpu_wh").toDouble()-.02)<1e-8,"time-integrated package energy");
        expect(stats.data()["igpu_wh"]==.005&&stats.data()["cores_wh"]==.01&&stats.data()["platform_wh"].isNull(),"separate domains and rejected PSys");
        stats.append(Obj{{"ac_online",0},{"battery",Obj{{"status","Discharging"},{"flow_w",18}}},
                         {"sampled_rtx_w",9},{"platform_w",12},{"ram_w",3}},2);
        stats.append(Obj{{"ac_online",1},{"battery",Obj{{"status","Discharging"},{"flow_w",18}}}},2);
        auto e=stats.data();
        expect(e.value("battery_s")==2&&e.value("gpu_s")==2&&e.value("ram_w_s")==2&&
               e.value("platform_s")==2&&e.value("battery_wh")==.01,"domain coverage and AC exclusion");
        puts("Resources, passive GPU, 32 CPUs, sorted processes, events, menu and energy passed.");
    }
};
}
