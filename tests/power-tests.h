// SPDX-License-Identifier: GPL-3.0-only
#pragma once
namespace powerplan {
struct PowerTests {
    static void expect(bool ok,const char* why){if(!ok)qFatal("Power tests failed: %s",why);}
    static void run(QWidget& window,Page& page){
        QCoreApplication::processEvents();
        expect(!page.running()&&page.chosen==automaticSlot(page.ac==0?0:1)&&!page.active,"source-aware passive opening");
        window.grab().save("power.png");
        for(int i=0;i<profileCount;i++){
            page.cards[i]->click();
            expect(page.chosen==i&&page.cards[i]->isChecked()&&!page.running(),"profile preview");
            expect(page.duration->currentData().toInt()==(i==4?5:i==3?10:0),"timed defaults");
            expect((page.duration->findData(0)<0)==(i>=3),"timer-only profiles");
        }
        QCoreApplication::processEvents();window.grab().save("max.png");
        page.select(1);
        Editor edit(&page,defaults(1));edit.show();QCoreApplication::processEvents();
        auto table=edit.findChild<QTableWidget*>();
        expect(table&&table->rowCount()==24,"physical CPU rows");
        auto limit=qobject_cast<QSpinBox*>(table->cellWidget(1,2));
        expect(limit->maximum()==2200&&limit->value()==2200,"protected ceiling");
        edit.grab().save("power-editor.png");edit.close();
        QTemporaryDir tmp;
        Records store(tmp.path());
        auto changed=defaults(1);changed.cpu[0].mhz=changed.cpu[1].mhz=3100;
        expect(store.savePlan(changed).isEmpty()&&Records(tmp.path()).plans[1]==changed,"preset persistence");
        {
            QJsonArray rows;
            for(int i=0;i<4;i++)rows<<QString::fromStdString(store.plans[i].encode());
            QFile old(tmp.filePath("profiles.json"));
            auto bytes=QJsonDocument(curves::seal({{"schema","desk.power.v1"},{"plans",rows}})).toJson();
            expect(old.open(QIODevice::WriteOnly)&&old.write(bytes)==bytes.size(),"old presets fixture");old.close();
            Records migrated(tmp.path());
            expect(migrated.planIssue.isEmpty()&&migrated.plans[1]==changed&&migrated.plans[4]==defaults(4),"upgrade four presets");
            expect(old.open(QIODevice::ReadOnly)&&old.readAll()==bytes,"no implicit save");old.close();
            expect(migrated.savePlan(defaults(4)).isEmpty()&&Records(tmp.path()).plans==migrated.plans,"five presets roundtrip");
        }
        changed.cpu[2].mhz=changed.cpu[3].mhz=2300;
        expect(!store.savePlan(changed).isEmpty(),"reject unsafe preset");
        Summary stats;
        auto sample=Reading{{"thermal",QJsonObject{{"package_c",60},{"rpm",QJsonObject{{"fan1",0},{"fan2",4000}}}}},
                            {"throttle_ms",12},{"package_w",40}};
        stats.append(sample,2);stats.append(sample,9);
        const auto data=stats.data();
        expect(data["ms_min"]==360 && data["seconds"]==2&&data["fan1"]==0&&data["fan2"]==4000,"gap-aware statistics");
        Summary fast;
        for(double dt:{0.2,0.5,1.0,2.0,5.0})fast.append(sample,dt);
        expect(fast.intervals==5 && std::abs(fast.seconds-8.7)<1e-6,"subsecond workload accounting");
        expect(store.add(data).isEmpty()&&Records(tmp.path()).history.first()==data,"trial persistence");
        QJsonArray rows;
        for(int i=0;i<32;i++){
            auto c=defaults(1).cpu[i];
            rows<<QJsonObject{{"policies",QJsonArray{i}},{"max_mhz",c.mhz},{"governor","powersave"},{"epp",hints[c.epp]}};
        }
        sample["model"]="AORUS 16X ASG";sample["turbo_disabled"]=0;sample["cpu_driver"]="intel_pstate";
        sample["ac_online"]=1;sample["policies"]=rows;
        expect(decodePolicies(sample)==defaults(1).cpu,"32 CPU readback");
        expect(timeText(90061)=="25h 01m 01s" && timeText(75)=="1m 15s" &&
               timeText(0.25)!="0 s" && timeText(3600)=="1h 00m 00s","elapsed time formatting");
        Page statsPage;
        statsPage.show(); // Hidden pages collect intervals but defer table painting.
        auto base=cooling::bootSeconds();
        auto send=[&](Plan plan,int ac,double t,double c,double ram,bool gap=false){
            Reading s=sample;
            QJsonArray policies;
            for(int i=0;i<32;i++){
                const auto p=plan.cpu[i];
                policies<<QJsonObject{{"policies",QJsonArray{i}},{"max_mhz",p.mhz},{"governor","powersave"},{"epp",hints[p.epp]}};
            }
            s["policies"]=policies;s["ac_online"]=ac;s["boot_s"]=base+t;s["gap"]=gap;
            s["thermal"]=QJsonObject{{"package_c",c},{"spd5118_max_c",c-20}};
            if(ram>=0)s["memory"]=QJsonObject{{"ram_used_gib",ram}};
            if(!ac){s["package_w"]=QJsonValue::Null;s["ram_w"]=2;}
            statsPage.observe(s,false);
        };
        auto cell=[&](int r,int c){return statsPage.table->item(r,c)->text();};
        send(defaults(2),1,0,70,30);
        expect(statsPage.currentName=="Work · AC" && !statsPage.table->rowCount() &&
               statsPage.aggregate.isEmpty(),"first reading classified, no phantom row");
        send(defaults(2),1,2,80,20);
        expect(statsPage.table->rowCount()==2 && cell(0,0)=="Work · AC" &&
               cell(1,0)=="All profiles" && statsPage.table->isColumnHidden(7),"first valid Work interval");
        send(defaults(2),1,20,99,70,true);
        expect(statsPage.allProfiles.seconds==2 && statsPage.currentName=="Work · AC","gap excluded");
        send(defaults(0),0,22,45,13);
        send(defaults(0),0,26,50,5);
        auto total=statsPage.allProfiles.data();
        expect(statsPage.table->rowCount()==3 && cell(0,0)=="Quiet · Battery" &&
               cell(2,0)=="All profiles" && total["seconds"]==6 && total["mean"]==60 &&
               total["peak"]==80 && total["ram_mean_gib"]==10 && total["ram_peak_gib"]==20 &&
               total["dimm_mean_c"]==40 && total["dimm_peak_c"]==60 &&
               total["watts_s"]==2 && total["watts"]==40 && total["ram_w_s"]==4 &&
               !statsPage.table->isColumnHidden(7),"weighted coverage and peaks across sources");
        changed=defaults(1);send(changed,1,28,44,10);
        changed.cpu[0].mhz=changed.cpu[1].mhz=2900;
        send(changed,1,30,44,-1);
        expect(statsPage.table->rowCount()==3,"ignore single transient policy");
        send(changed,1,32,55,-1);
        expect(cell(0,0)=="Custom / External · AC" && cell(0,6)=="— / —" &&
               statsPage.allProfiles.ramS==6 && statsPage.allProfiles.seconds==8,"external label and missing RAM");
        statsPage.observe({},true);
        send(changed,1,34,80,53);
        expect(statsPage.allProfiles.seconds==8,"missing telemetry breaks continuity");
        auto oldTrial=data;oldTrial["profile"]="System · AC";oldTrial["task"]="Legacy";
        statsPage.records.history=QJsonArray{oldTrial};
        statsPage.view->setCurrentIndex(1);
        expect(statsPage.table->rowCount()==1 && cell(0,0)=="Custom / External · AC  /  Legacy" &&
               cell(0,6)=="— / —" && statsPage.table->isColumnHidden(8),"old trials survive without invented RAM");
        statsPage.view->setCurrentIndex(0);
        expect(statsPage.table->rowCount()==4 && cell(3,0)=="All profiles","session survives trial switch");
        puts("Session labels, uptime, gaps, weighted totals, optional RAM, legacy trials and independent coverage passed.");
        Page defaultsPage;
        for(int ac:{1,0,1}){
            auto reading=sample;
            const auto plan=defaults(automaticSlot(ac));
            QJsonArray policies;
            for(int i=0;i<32;i++){
                const auto p=plan.cpu[i];
                policies<<QJsonObject{{"policies",QJsonArray{i}},{"max_mhz",p.mhz},{"governor","powersave"},{"epp",hints[p.epp]}};
            }
            reading["policies"]=policies;reading["ac_online"]=ac;
            reading["boot_s"]=cooling::bootSeconds()+(ac?0:1);
            defaultsPage.observe(reading,false);
            defaultsPage.marker=ac;
            defaultsPage.refresh();
            expect(defaultsPage.chosen==(automaticSlot(ac))&&defaultsPage.automatic()&&
                   defaultsPage.status->text().contains("Default")&&!defaultsPage.running(),"automatic preset and status");
            defaultsPage.presentPlan(3);
            expect(defaultsPage.issue().isEmpty(),"confirmed timed override available");
            defaultsPage.marker=-1;
            expect(!defaultsPage.issue().isEmpty(),"unrecognized starting ceiling remains protected");
        }
        rows.removeLast();sample["policies"]=rows;
        expect(!decodePolicies(sample),"reject partial readings");
        expect(!page.running(),"no CPU helper from tests");
        puts("Power controls, readbacks, trial statistics and CPU protections passed.");
    }
};
}
