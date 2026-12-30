// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtTest/QTest>
namespace cooling {
struct OverviewTests{
    static void expect(bool ok,const char* msg){if(!ok)qFatal("Overview test failed: %s",msg);}
    static void run(Overview& view){
        const auto live=view.latest;
        expect(!live.isEmpty() && view.stamp->text().endsWith(timeAt(live)),"live sample");
        for(auto l:view.findChildren<QLabel*>())
            if(l->isVisible())expect(l->width()>=l->fontMetrics().horizontalAdvance(l->text())-1,"unclipped labels");
        auto first=live;
        first["sample_time"]="2024-01-15T12:00:00Z";
        first["memory"]=QJsonObject{{"ram_installed_gib",64},{"ram_reserved_gib",1.0497},
            {"ram_total_gib",62.9503},{"ram_used_gib",14.1551},{"ram_available_gib",48.7952},
            {"swap_total_gib",8.0001},{"swap_used_gib",1.33504},{"swap_available_gib",6.66506}};
        first["source_age_s"]=QJsonObject{{"energy",1.2},{"ram_temperature",0.7}};
        first["package_w"]=15.2;first["interval_s"]=2;
        first["thermal"]=QJsonObject{{"rpm",QJsonObject{{"fan1",0},{"fan2",2500}}},
                                    {"other_c",QJsonObject{{"spd5118/1-0052",46.25}}}};
        first["disks"]=QJsonObject{{"sda",QJsonObject{{"read_mib_s",4}}}};
        first["disk_names"]=QJsonArray{"sda"};
        first["battery"]=QJsonObject{{"percent",61},{"status","Charging"}};
        view.observe(first,false);
        expect(view.installed->text()=="64.00 GiB" && view.reserved->text()=="1.05 GiB" &&
               view.used->text()=="14.16 GiB" && view.available->text()=="48.79 GiB","reconcile visible totals");
        expect(view.swap->text().contains("6.66 GiB") && view.one->text()=="0 RPM" &&
               view.dimm1->text()=="—" && view.dimm2->text().startsWith("46."),"swap and fixed channel positions");
        expect(metrics[14].format(metrics[14].value(first))==view.available->text() &&
               first.value("memory")["ram_available_gib"].toDouble()==48.7952,"charts agree without altering source");
        view.hold->click();
        Reading next{{"sample_time","2024-01-15T12:00:02Z"},{"gap",true},{"gpu_runtime_after","active"}};
        view.observe(next,false);
        expect(view.stamp->text().startsWith("Held") && view.stamp->text().endsWith(timeAt(first)) &&
               view.timing->text().contains("1.20 s old") && view.draw->text()=="15.2 W" &&
               view.two->text()=="2500 RPM" && view.battery->text().startsWith("61%") &&
               view.disks->rowCount()==1 && view.used->text()=="14.16 GiB","held frame stays intact");
        view.hold->click();
        expect(view.stamp->text().endsWith(timeAt(next)) && view.timing->text()=="Sample gap" &&
               view.draw->text()=="—" && view.two->text()=="—" && view.installed->text()=="—" &&
               view.used->text()=="—" && view.disks->rowCount()==0 && view.gpu->text()=="Active",
               "resume replaces all values, including absent sources");
        view.observe(next,true);expect(view.stamp->text().startsWith("Stale"),"stale badge");
        next["disk_names"]=QJsonArray{"nvme0n1","sdb"};
        next["thermal"]=QJsonObject{{"other_c",QJsonObject{{"nvme/nvme0",41.5}}}};
        view.observe(next,false);
        expect(view.disks->rowCount()==2 && view.disks->item(0,1)->text()=="—" &&
               view.disks->item(0,4)->text()=="41.5 °C" && view.disks->item(1,4)->text()=="—",
               "retain measured device temperatures without carrying rates across gaps");
        next["disk_names"]=QJsonArray{"sda","sdb"};
        next["archive_hdd"]=QJsonObject{
            {"sda",QJsonObject{{"label","Disk B"},{"state","idle"},{"age_s",1}}},
            {"sdb",QJsonObject{{"label","Disk A"},{"state","ok"},{"age_s",19},{"c",46}}}};
        view.observe(next,false);
        expect(view.disks->item(0,0)->text()=="Disk B  ·  sda" && view.disks->item(0,4)->text()=="Idle · skipped" &&
               view.disks->item(1,0)->text()=="Disk A  ·  sdb" && view.disks->item(1,4)->text()=="46 °C  ·  19 s old","archive mapping and age");
        view.hold->click();
        next.remove("archive_hdd");view.observe(next,false);
        expect(view.disks->item(1,4)->text().startsWith("46 °C"),"held SMART temperature");
        view.hold->click();
        expect(view.disks->item(1,4)->text()=="—" && view.disks->item(1,0)->text()=="sdb","unplug clears SMART and name");
        view.observe(live,false);
        puts("Overview synchronization, precision, missing sources and hold/resume passed.");
    }
};
struct CoolingTests{
    static void expect(bool ok,const char* msg){if(!ok)qFatal("Desk test failed: %s",msg);}
    static void timing(QWidget& window,Sampling& options,Page &page){
        expect(!page.history.empty() && page.refreshMs==1000,"started on one second");
        for(int ms:{200,500,2000,5000,1000}){
            options.desk->setCurrentIndex(options.desk->findData(ms));
            const auto start=page.history.size();
            const int count=ms==200?12:ms==500?6:3;
            QElapsedTimer clock;clock.start();
            while(page.history.size()<start+count && clock.elapsed()<(count+1)*ms+3000)QTest::qWait(15);
            expect(page.history.size()>=start+count && !page.stale,"timely pipe replies after switching");
            QList<double> times;
            for(auto i=start+1;i<page.history.size();i++){
                const auto& s=page.history.at(i);
                expect(s["refresh_ms"]==ms && !s["gap"].toBool() &&
                       s["load_pct"].isDouble() && !s["disks"].toObject().isEmpty(),"load and disk rates at every setting");
                times<<s["interval_s"].toDouble()*1000;
            }
            std::sort(times.begin(),times.end());
            const auto median=times.at(times.size()/2);
            printf("Target %d ms, median %.0f ms, range %.0f–%.0f ms. HDD preference %d s.\n",
                   ms,median,times.first(),times.last(),options.hdd->currentData().toInt());fflush(stdout);
            expect(std::abs(median-ms)<ms*.15+15 && options.hdd->currentData()==30,"target interval independent of HDD");
            if(ms==200)window.grab().save("overview-fast.png");
        }
        qApp->exit(0);
    }
    static void rates(Sampling& options,Page &page,const QString& settings,const QString& interval){
        expect(options.refreshMs()==1000 && page.ticker.interval()==1000 &&
               options.hdd->isEnabled() && options.hdd->currentData()==30,"independent interval defaults");
        for(int ms:{200,500,1000,2000,5000}){
            options.desk->setCurrentIndex(options.desk->findData(ms));
            for(int seconds:{10,30,60}){
                options.hdd->setCurrentIndex(options.hdd->findData(seconds));
                QWidget root;auto layout=new QHBoxLayout(&root);
                Sampling restored(layout,settings,interval);
                expect(page.refreshMs==ms && restored.refreshMs()==ms && restored.hdd->currentData()==seconds,
                       "all 15 saved combinations");
            }
        }
        options.hdd->setCurrentIndex(options.hdd->findData(30));
        options.desk->setCurrentIndex(options.desk->findData(1000));
        auto sample=page.history.last();
        sample["refresh_ms"]=200;
        sample["sample_time"]="2024-01-15T13:02:06.731Z";
        expect(timeAt(sample).endsWith(".731"),"milliseconds for fast sampling");
        puts("Separate refresh and HDD choices, saved preferences and timestamps passed.");
    }
    static void run(QWidget& window,Page &page,Overview& view,QTabWidget& tabs){
        page.ticker.stop();
        expect(page.history.size()>=2,"live pipe replies");
        expect(!page.stale,"live state");
        expect(page.history.last()["load_pct"].isDouble(),"second CPU sample");
        window.grab().save("cooling.png");
        auto plot=page.top->graph;
        const auto first=page.history.first();
        QPoint target(plot->area.left()+1,plot->area.center().y());
        QTest::mouseMove(plot,target);
        expect(plot->hover==0 && page.bottom->graph->hover==0,"linked cursor");
        QTest::mouseClick(plot,Qt::LeftButton,{},target);
        expect(view.held && tabs.currentWidget()==&view && view.stamp->text().endsWith(timeAt(first)) &&
               view.used->text()==gib(memoryFigures(first)["ram_used_gib"]),"opening a past sample from a chart");
        window.grab().save("held.png");
        view.hold->click();
        expect(!view.held && view.stamp->text().endsWith(timeAt(page.history.last())),"return to newest sample");
        tabs.setCurrentWidget(&page);
        puts("Linked chart hover and historical snapshot navigation passed.");
        page.charts->click();
        expect(page.top->choice->currentIndex()==7 && page.bottom->choice->currentIndex()==8,"paired charts");
        QCoreApplication::processEvents();
        for(auto c:{page.top,page.bottom})
            expect(c->value->width()>=c->value->fontMetrics().horizontalAdvance(c->value->text()),"fan value fits");
        window.grab().save("fans.png");
        page.charts->click();
        expect(page.top->choice->currentIndex()==0 && page.bottom->choice->currentIndex()==1,"previous charts");
        expect(fanText(QJsonObject{{"thermal",QJsonObject{{"rpm",QJsonObject{{"fan2",3100}}}}}})=="— / 3100 RPM",
               "missing fan one keeps fan two in position");
        page.details->show();
        for(int i=0;i<4;i++){
            page.details->tabs->setCurrentIndex(i);page.render();
            expect(page.details->tables[i]->rowCount()>=7,"diagnostic rows");
            page.details->grab().save(QString("details%1.png").arg(i));
        }
        page.details->hide();
        auto sample=page.history.last();
        sample["thermal"]=QJsonObject{{"package_c",67},{"rpm",QJsonObject{{"fan1",0},{"fan2",3100}}}};
        expect(fanText(sample)=="0 / 3100 RPM","measured zero preserved");
        expect(!valid({}),"empty sample rejected");
        double t=sample["boot_s"].toDouble();
        page.history.clear();
        // Prepopulate a long session, exercising trimming and all chart windows.
        for(int i=0;i<460;i++){
            sample["boot_s"]=t+=2;
            sample["new_events"]=0;sample["throttle_ms"]=0;
            page.history<<sample;
        }
        sample["boot_s"]=t+=2;sample["new_events"]=3;sample["throttle_ms"]=52;
        page.accept(sample);
        expect(page.history.size()==451 && page.visibleRows().size()==31,"one-minute window");
        page.range->setCurrentIndex(1);expect(page.visibleRows().size()==151,"five-minute window");
        page.range->setCurrentIndex(2);expect(page.visibleRows().size()==451,"fifteen-minute history");
        Summary stats(page.history);
        expect(stats.events==3 && stats.ms==52,"package throttling delta");
        for(int i=0;i<metrics.size();i++){page.top->choice->setCurrentIndex(i);page.top->graph->grab();}
        page.markStale();expect(page.stamp->text().startsWith("Stale"),"stale badge");
        sample["boot_s"]=t+=15;sample["swap_in_mib_s"]=1;sample["swap_out_mib_s"]=2;
        page.accept(sample);
        expect(page.history.last()["gap"].toBool() && page.history.last()["new_events"].isNull() &&
               page.history.last()["interval_s"].isNull() && page.history.last()["package_w"].isNull() &&
               page.history.last()["disks"].toObject().isEmpty() && page.history.last()["swap_in_mib_s"].isNull() &&
               page.history.last()["swap_out_mib_s"].isNull(),"resume gap");
        QTemporaryDir tmp;
        expect(tmp.isValid(),"temporary capture");
        page.startRecording(tmp.filePath("record"));
        sample["boot_s"]=t+=2;
        auto ranked=sample;ranked["swap_groups"]=QJsonObject{{"source","local names"}};
        page.accept(ranked);page.stopRecording();
        expect(!page.history.last().contains("swap_groups"),"exclude app names from history");
        QFile recorded(tmp.filePath("record.jsonl"));
        expect(recorded.open(QIODevice::ReadOnly)&&recorded.readAll()==encode(sample),"continuous recording");
        page.exportRows(tmp.filePath("export.jsonl"),{sample,sample});
        QFile saved(tmp.filePath("export.jsonl"));
        expect(saved.open(QIODevice::ReadOnly)&&saved.readAll()==encode(sample)+encode(sample),"history export");
        page.history.clear();
        for(int i=0;i<4503;i++){sample["boot_s"]=i/5.;page.history<<sample;}
        sample["boot_s"]=4503/5.;page.accept(sample);
        expect(page.history.size()==4501 && page.visibleRows().size()==4501,"fifteen minutes at 200 ms");
        page.accept({});
        expect(page.stale,"malformed input");
        puts("Live telemetry, four diagnostics views, charts, clock gaps, throttling, recording and export passed.");
        qApp->exit(0);
    }
};
}
