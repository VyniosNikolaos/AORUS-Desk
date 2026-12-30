// SPDX-License-Identifier: GPL-3.0-only
#pragma once
namespace cooling {
struct ZramTests {
    static void expect(bool ok,const char* why){if(!ok)qFatal("ZRAM test failed: %s",why);}
    static void run(QWidget& window,ZramPage& page){
        auto original=page.latest;
        auto s=Reading{{"sample_time","2024-01-15T12:00:00Z"},{"boot_s",bootSeconds()},
            {"memory",QJsonObject{{"swap_total_gib",32},{"swap_used_gib",12},{"some_avg10_pct",1.25},{"full_avg10_pct",0.30}}},
            {"zram",QJsonObject{{"devices",1},{"algorithms",QJsonArray{"zstd"}},{"used_gib",12},
                {"ram_gib",4.25},{"compressed_gib",4},{"original_gib",11.5},{"overhead_gib",0.25},{"gap_gib",0.5},{"ratio",2.875},{"saved_gib",7.25},{"backing","none"}}},
            {"swap_in_mib_s",0.125},{"swap_out_mib_s",1.5}};
        QJsonArray rows;
        QStringList names={"Web browser","Editor","File manager","Build service","Terminal","Audio service","Settings","Preview"};
        for(int i=0;i<names.size();i++)rows<<QJsonObject{{"name",names[i]},{"bytes",4294967296./(i+1)}};
        QJsonObject groups{{"source","cgroup"},{"rows",rows}};
        page.observe(s,groups);
        expect(page.logical->text()=="12.00 GiB" && page.allocated->text()=="4.25 GiB" &&
            page.ratio->text()=="2.88×" && page.saved->text()=="7.25 GiB","separate swap and compression metrics");
        expect(page.in->text()=="128.0 KiB/s" && page.out->text()=="1.50 MiB/s" &&
            page.some->text()=="1.25%" && page.full->text()=="0.30%","rate units and memory pressure");
        expect(page.table->rowCount()==8 && page.table->item(0,0)->text()=="Web browser" &&
               !page.wantsGroups(),"group summary and throttle");
        QCoreApplication::sendPostedEvents(nullptr,QEvent::LayoutRequest);
        expect(page.system->width()>=page.system->sizeHint().width() &&
               page.system->text().contains("12.00 GiB used of 32.00 GiB"),"entire system swap total visible");
        expect(page.detail->text().contains("0.25 GiB")&&page.detail->text().contains("0.50 GiB"),"display gap and overhead");
        window.grab().save("zram.png");
        auto timed=s;timed["boot_s"]=s.value("boot_s").toDouble()+5;
        auto changed=rows.first().toObject();changed["bytes"]=changed.value("bytes").toDouble()-5242880;
        changed["in_rate"]=1.5;changed["out_total"]=12;rows[0]=changed;groups["rows"]=rows;page.observe(timed,groups);
        expect(page.table->item(0,3)->text()=="-1.000","signed swap occupancy delta");
        expect(page.table->item(0,4)->text()=="1.500"&&page.table->item(0,7)->text()=="12.000","logical traffic columns");
        page.hold->click();
        Reading blank{{"sample_time","2024-01-15T12:00:15Z"},{"boot_s",bootSeconds()+15},{"gap",true},
                      {"zram",QJsonObject{{"devices",0},{"other_swap",true}}}};
        page.observe(blank,{});
        expect(page.logical->text()=="12.00 GiB"&&!page.wantsGroups(),"held amounts and names");
        page.hold->click();
        expect(page.logical->text()=="—" && page.table->rowCount()==0 && page.mode->text()=="Non-ZRAM swap",
               "gap clears rates and ranking");
        page.markStale();expect(page.stamp->text().startsWith("Stale"),"stale badge");
        page.observe(original,{});
        puts("Swap activity, ZRAM totals, groups, hold, gaps and pressure passed.");
    }
};
} // namespace cooling
