// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Included by resources.h after the common table and chart types.
namespace insights {
class ProcessModel final:public QAbstractTableModel{
public:
    const QList<Column> columns={{"name","Process",-1,175},{"pid","PID",0,86},{"state","State",-1,76},
        {"cpu","CPU %",1},{"rss","RSS MiB",1},{"swap","Swap MiB",1},{"read","Read MiB/s",2},
        {"write","Write MiB/s",2},{"threads","Threads",0},{"faults","Major/s",2},{"swap_change","Swap Δ MiB/s",2},
        {"down","TCP ↓ MiB/s",3},{"up","TCP ↑ MiB/s",3},{"sockets","TCP",0},{"vram","RTX MiB",1},
        {"resident","Intel MiB",1},{"render","Render %",1},{"video","Video %",1}};
    Arr rows;
    int rowCount(const QModelIndex& parent={})const override{return parent.isValid()?0:rows.size();}
    int columnCount(const QModelIndex& parent={})const override{return parent.isValid()?0:columns.size();}
    QVariant headerData(int i,Qt::Orientation o,int role)const override{
        if(o==Qt::Horizontal&&role==Qt::DisplayRole)return columns.at(i).title;
        return {};
    }
    QVariant data(const QModelIndex& idx,int role=Qt::DisplayRole)const override{
        if(!idx.isValid())return {};
        const auto& col=columns.at(idx.column());
        if(role==Qt::TextAlignmentRole)return int(Qt::AlignVCenter|(col.decimals>=0?Qt::AlignRight:Qt::AlignLeft));
        if(role!=Qt::DisplayRole&&role!=Qt::UserRole&&role!=Qt::ToolTipRole)return {};
        const auto value=rows.at(idx.row())[col.key];
        if(role==Qt::UserRole)return value.isDouble()?QVariant(value.toDouble()):value.toVariant();
        auto text=value.isDouble()?f(value,std::max(0,col.decimals)):str(value);
        return role==Qt::ToolTipRole?text.toHtmlEscaped():text;
    }
    void replace(Arr data){
        if(rows.size()!=data.size()){beginResetModel();rows=std::move(data);endResetModel();return;}
        auto previous=rows;rows=std::move(data);
        int first=-1,last=-1;
        for(int i=0;i<rows.size();++i)if(previous.at(i)!=rows.at(i)){
            if(first<0)first=i;
            last=i;
        }
        if(first>=0)emit dataChanged(index(first,0),index(last,columns.size()-1));
    }
};

// Keep numeric data for all visible PIDs at process cadence, without retaining full JSON tables.
// Start ticks prevent merging a reused PID. Building a chart only touches the requested process.
class ProcessHistory{
    inline static const QStringList keys={"cpu","rss","read","write","swap","swap_change","faults","down","up",
                            "vram","resident","render","sockets","opened","closed","video","threads"};
    struct Record{qint64 start;int pid;QString name;std::array<float,17> values;};
    struct Sample{double t;QList<Record> rows;};
    QList<Sample> samples;
    qsizetype count=0;
public:
    void append(double now,const Arr& rows){
        Sample sample{now,{}};sample.rows.reserve(rows.size());
        for(V r:rows){
            Record entry{r["start"].toString().toLongLong(),r["pid"].toInt(),r["name"].toString(),{}};
            for(int j=0;j<keys.size();++j)entry.values[j]=r[keys.at(j)].toDouble(NAN);
            sample.rows.append(std::move(entry));
        }
        count+=sample.rows.size();samples.append(std::move(sample));
        while(!samples.isEmpty()&&(count>75000||now-samples.first().t>900||samples.size()>901))
            count-=samples.takeFirst().rows.size();
    }
    Arr selected(const Arr& points,const QString& id)const{
        int pid=id.section('/',0,0).toInt();auto start=id.section('/',1).toLongLong();
        Arr result;int i=0;
        for(V p:points){
            auto t=p["t"].toDouble();
            while(i<samples.size()&&samples[i].t<t)++i;
            if(i==samples.size())break;
            if(samples[i].t!=t)continue;
            for(const auto& r:samples[i].rows){
                if(r.pid!=pid||r.start!=start)continue;
                Obj data{{"name",r.name},{"pid",pid},{"start",QString::number(start)}};
                for(int j=0;j<keys.size();++j)if(std::isfinite(r.values[j]))data[keys.at(j)]=r.values[j];
                Obj row=p.toObject();row["processes"]=Arr{data};result<<row;break;
            }
        }
        return result;
    }
};

class Incidents{
    Arr ring;
    QHash<QString,double> last;
    int serial=0;
    QString file;
    QThreadPool writers;
    std::atomic<bool> failed=false;
    static Obj compact(const Obj& row){
        Obj clean;
        for(auto k:{"t","io","cpu","memory","lag","busy","latency","temp","load","watts","fan","gpu_pct",
                    "cores_w","igpu_w","platform_w","limit_n","power_limit","pl1","pl2","sensor_n","sensor_span","peak_temp","peak_watts","peak_in","peak_out","gpu_temp","gpu_w","vram","ram","faults","swap","swap_in","swap_out","charge","throttle",
                    "fan2","retrans_s","download","upload","kwin","plasma","base_age","age","ac"})
            if(row[k].isDouble())clean[k]=row[k];
        if(row["gap"].isBool())clean["gap"]=row["gap"];
        if(QTime::fromString(row["clock"].toString(),"HH:mm:ss").isValid())clean["clock"]=row["clock"];
        if(QDate::fromString(row["day"].toString(),Qt::ISODate).isValid())clean["day"]=row["day"];
        return clean;
    }
    static bool save(QString path,Arr events){
        // No process, device or application identifiers, paths, command lines or probe targets.
        Arr records;
        for(V e:events){
            Arr points;
            for(V point:e["points"].toArray())points.append(compact(point.toObject()));
            records<<Obj{{"kind",e["kind"]},{"point",compact(e["point"].toObject())},{"points",points}};
        }
        const auto bytes=QJsonDocument(Obj{{"version",1},{"events",records}}).toJson(QJsonDocument::Compact);
        const auto dir=QFileInfo(path).absolutePath();
        if(bytes.size()>8*1024*1024||QFileInfo(path).isSymLink()||QFileInfo(dir).isSymLink()||
           !QDir().mkpath(dir,QFileDevice::ReadOwner|QFileDevice::WriteOwner|QFileDevice::ExeOwner))return false;
        QSaveFile out(path);
        return out.open(QIODevice::WriteOnly)&&out.setPermissions(QFile::ReadOwner|QFile::WriteOwner)&&
               out.write(bytes)==bytes.size()&&out.commit();
    }
public:
    Arr events;
    bool enabled=false,dirty=false;
    Incidents(){writers.setMaxThreadCount(1);}
    ~Incidents(){flush(true);writers.waitForDone();}
    bool archive(const QString& path,bool on){
        if(!on){enabled=false;writers.waitForDone();return true;}
        if(!file.isEmpty()){enabled=true;dirty=true;return true;}
        QFile src(path);
        if(QFileInfo(path).isSymLink()||QFileInfo(QFileInfo(path).absolutePath()).isSymLink())return false;
        if(src.exists()){
            if(!src.open(QIODevice::ReadOnly)||src.size()>8*1024*1024)return false;
            auto data=QJsonDocument::fromJson(src.readAll()).object();
            if(data["version"]!=1||!data["events"].isArray())return false;
            Arr prior;
            for(V event:data["events"].toArray()){
                auto p=compact(event["point"].toObject());
                if(!p["t"].isDouble()||!event["kind"].isString()||!event["points"].isArray()||
                   event["points"].toArray().size()>256||prior.size()>=40)return false;
                Arr samples;
                for(V sample:event["points"].toArray())samples.append(compact(sample.toObject()));
                prior<<Obj{{"kind",event["kind"].toString().left(64)},{"id",++serial},{"archived",true},
                      {"t",p.value("t")},{"point",p},{"points",samples}};
            }
            events=prior+events;
            while(events.size()>40)events.removeFirst();
        }
        file=path;enabled=true;dirty=!events.isEmpty();return true;
    }
    bool erase(const QString& path){
        if(enabled)return false;
        writers.waitForDone();
        if(QFileInfo(QFileInfo(path).absolutePath()).isSymLink()||QFileInfo(path).isSymLink()||(QFile::exists(path)&&!QFile::remove(path)))return false;
        events={};ring={};last.clear();file.clear();failed=false;dirty=false;return true;
    }
    bool writeFailed()const{return failed.load();}
    void flush(bool force=false){
        if(!enabled||(!dirty&&!force)||(!force&&writers.activeThreadCount()))return;
        if(force&&events.isEmpty()&&!dirty)return;
        dirty=false;
        writers.start([this,path=file,snapshot=events]{failed=!save(path,snapshot);});
    }
    Obj find(int id)const{
        for(V ev:events)if(ev["id"].toInt()==id)return ev.toObject();
        return {};
    }
    Arr list()const{
        Arr rows;
        for(V ev:events){
            auto p=ev["point"];
            rows.prepend(Obj{{"id",ev["id"]},{"time",p["day"].toString()+" "+p["clock"].toString()},
                {"kind",ev["kind"]},{"state",ev["archived"].toBool()?"Saved":ev["done"].toBool()?"Ready":"Capturing"}});
        }
        return rows;
    }
    void append(Obj p,Arr triggers,int captures=0){
        const double now=p.value("t").toDouble();
        while(!ring.isEmpty()&&(ring.size()>=160||now-ring.first()["t"].toDouble()>60))ring.removeFirst();
        ring<<p;
        for(int i=0;i<events.size();++i){
            auto e=events.at(i).toObject();
            if(e.value("archived").toBool()||e.value("done").toBool())continue;
            double dt=now-e.value("t").toDouble();
            if(dt<=0)continue;
            if(dt<=30){
                auto points=e.value("points").toArray();
                if(points.size()<256)points.append(p);
                e["points"]=points;
            }
            if(dt>=30){e["done"]=true;dirty=true;}
            events[i]=e;
        }
        for(int i=0;i<std::min(40,captures);++i)triggers.append("Manual capture");
        for(V reason:triggers){
            auto kind=reason.toString();
            static const QStringList transitions={"AC connected","Battery power","Power profile changed",
                "GPU wake","GPU idle","Network link changed","Resume","Reader interrupted"};
            if(kind.isEmpty()||(kind!="Manual capture"&&now-last.value(kind,-1e9)<(transitions.contains(kind)?5:90)))continue;
            last[kind]=now;
            events<<Obj{{"id",++serial},{"t",now},{"kind",kind},{"point",p},{"points",ring}};
            while(events.size()>40)events.removeFirst();
            dirty=true;
        }
    }
};

// A frozen copy, so the selected time series never moves while it is being inspected.
static void inspect(QWidget* owner,Arr points,double marker,QString pid={}){
    QDialog dlg(owner);dlg.setWindowTitle("Sample inspector");dlg.resize(960,590);
    auto layout=new QVBoxLayout(&dlg);auto bar=new QHBoxLayout;layout->addLayout(bar);
    QComboBox category,target,metric;
    category.addItems({"Drives","Disk activity","Group pressure","Blocked threads","Processes","System","Application IP"});
    for(auto box:{&category,&target,&metric}){bar->addWidget(box,1);box->setMinimumContentsLength(12);
        box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);}
    auto trace=new Trace;layout->addWidget(trace);
    auto table=new QTableWidget;layout->addWidget(table,1);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);table->verticalHeader()->hide();
    table->setAlternatingRowColors(true);table->setSelectionBehavior(QAbstractItemView::SelectRows);
    auto note=label("",9,muted);note->setWordWrap(true);layout->addWidget(note);
    const QStringList sources={"drives","apps","groups","blocked","processes","system","traffic"};
    const QList<QStringList> fields={{"r_ms","w_ms","queue","depth","busy","r_rate","w_rate","r_iops","w_iops","scsi","timeouts","scheduler"},
        {"ops","read","write","age"},{"io_some","io_full","memory_some","memory_full","cpu_some","cpu_full","age"},
        {"pid","tid","wait","age"},{"cpu","rss","read","write","swap","swap_change","faults","down","up","vram","resident","render","sockets","opened","closed"},
        {"io","memory","cpu","lag","kwin","plasma","busy","latency","ram","temp","watts","vram","base_age","age","ActiveOpens","PassiveOpens","EstabResets","InDatagrams","OutDatagrams","InErrors","retrans_s",
         "peak_temp","peak_watts","load","gpu_pct","gpu_temp","gpu_w","swap","swap_in","swap_out",
         "peak_in","peak_out","throttle","power_limit","pl1","pl2","limit_n","cores_w","igpu_w","platform_w",
         "fan","fan2","download","upload","charge","sensor_span","sensor_n"},
        {"ip_down","ip_up","rx","tx","traffic_age"}};
    const QMap<QString,QString> titles={{"r_ms","Read ms"},{"w_ms","Write ms"},{"queue","In flight"},{"depth","Avg queue"},
        {"busy","Busy %"},{"r_rate","Read MiB/s"},{"w_rate","Write MiB/s"},{"r_iops","Read IOPS"},{"w_iops","Write IOPS"},
        {"scsi","SCSI raw"},{"timeouts","Timeouts"},{"ops","IOPS"},{"read","Read MiB/s"},{"write","Write MiB/s"},
        {"age","Group age s"},{"base_age","Sensor age s"},{"cpu","CPU %"},{"rss","RSS MiB"},{"swap","Swap MiB"},
        {"swap_change","Swap Δ MiB/s"},{"faults","Major/s"},{"down","TCP ↓ MiB/s"},{"up","TCP ↑ MiB/s"},
        {"vram","RTX MiB"},{"resident","Intel MiB"},{"render","Render %"},{"lag","Desk ms"},{"kwin","KWin ms"},
        {"plasma","Plasma ms"},{"latency","Max mean ms"},{"ram","Available GiB"},{"temp","CPU °C"},{"watts","CPU W"},
        {"io","I/O full %"},{"memory","Memory full %"},{"wait","Wait channel"},{"ActiveOpens","TCP opens/s"},{"PassiveOpens","TCP accepts/s"},
        {"EstabResets","TCP resets/s"},{"InDatagrams","UDP in/s"},{"OutDatagrams","UDP out/s"},
        {"ip_down","IP ↓ MiB/s"},{"ip_up","IP ↑ MiB/s"},{"rx","Session RX MiB"},{"tx","Session TX MiB"},
        {"traffic_age","IP age s"},{"download","Download MiB/s"},{"upload","Upload MiB/s"},{"peak_temp","Peak CPU °C"},
        {"peak_watts","Peak CPU W"},{"peak_in","Peak in MiB/s"},{"peak_out","Peak out MiB/s"},{"throttle","Thermal ms"},
        {"swap_in","Swap in MiB/s"},{"swap_out","Swap out MiB/s"},{"power_limit","Power-limited %"},{"pl1","PL1 %"},
        {"pl2","PL2 / PL3 %"},{"limit_n","Limit samples"},{"cores_w","CPU cores W"},{"igpu_w","Intel GPU W"},
        {"platform_w","Screened PSys W"},{"gpu_pct","RTX %"},{"gpu_w","RTX W"},{"gpu_temp","RTX °C"},
        {"load","CPU load %"},{"fan","Fan 1 RPM"},{"fan2","Fan 2 RPM"},{"charge","Battery %"},
        {"sensor_span","Sensor span s"},{"sensor_n","Sensor samples"},{"InErrors","UDP errors/s"},{"retrans_s","Retransmits/s"}};
    QMap<QString,Arr> data;
    auto redraw=[&]{
        int i=category.currentIndex();
        auto keys=fields.at(i);
        auto rows=data.value(target.currentData().toString());
        trace->display(rows,metric.currentData().toString(),marker);
        QStringList headings{"Time"};
        for(auto key:keys)headings<<titles.value(key,QString(key).replace('_',' '));
        table->clear();table->setColumnCount(headings.size());table->setHorizontalHeaderLabels(headings);
        table->setRowCount(rows.size());
        for(int n=0;n<rows.size();n++){
            auto row=rows.at(n);
            for(int j=0;j<headings.size();++j){
                auto v=row[j?keys.at(j-1):QString("clock")];
                auto item=new QTableWidgetItem(v.isDouble()?QString::number(v.toDouble(),'g',5):str(v));
                if(row["t"].toDouble()==marker)item->setForeground(teal);
                table->setItem(n,j,item);
            }
        }
        table->resizeColumnsToContents();
        note->setText(rows.isEmpty()?"No samples in this window. Saved events contain system values only. Processes require an open Processes or TCP view.":
            "Snapshot at sample time. Group PSI uses 10 s averages. Group age includes cached readings. Missing counters appear as dashes.");
        if(i==0){
            QMap<QString,QPair<double,double>> waits;
            for(V r:rows)for(auto k:{"r","w"}){
                auto prefix=QString(k);
                if(!r[prefix+"_ms"].isDouble()||!r["seconds"].isDouble())continue;
                double n=r[prefix+"_iops"].toDouble()*r["seconds"].toDouble();
                auto &w=waits[str(r["scheduler"])];w.first+=r[prefix+"_ms"].toDouble()*n;w.second+=n;
            }
            QStringList totals;
            for(auto it=waits.begin();it!=waits.end();++it)if(it->second>0)
                totals<<it.key()+"   "+f(it->first/it->second,2," ms")+" across "+f(it->second,0," requests");
            if(!totals.isEmpty())note->setText("Observed mean wait by scheduler   ·   "+totals.join("    /    ")+"   ·   Workloads may differ.");
        }
    };
    auto rebuild=[&]{
        QSignalBlocker one(target),two(metric);target.clear();metric.clear();data.clear();
        int i=category.currentIndex();
        for(auto key:fields.at(i))if(key!="scheduler"&&key!="wait")metric.addItem(titles.value(key,QString(key).replace('_',' ')),key);
        auto src=sources.at(i);
        for(V p:points){
            auto rows=i==5?Arr{p}:p[src].toArray();
            for(V item:rows){
                auto name=str(item["name"]),id=name;
                if(i==5)name=id="All samples";
                if(i==1||i==2){id=item["group"].toString()+item["disk"].toString();if(i==1)name+=" · "+str(item["disk"]);}
                if(i==3||i==4){
                    auto code=f(item["pid"],0);
                    id=code+"/"+(i==3?f(item["tid"],0):item["start"].toString());
                    name+=" · "+code+(i==3?"/"+f(item["tid"],0):QString());
                }
                if(!data.contains(id))target.addItem(name,id);
                auto row=item.toObject();
                for(auto key:{"t","clock","age","gap","seconds"})row[key]=p[key];
                if(i==6){
                    row["ip_down"]=item["down"];row["ip_up"]=item["up"];row["traffic_age"]=p["traffic_age"];
                }
                data[id].append(row);
            }
        }
        if(!pid.isEmpty()&&i==4&&target.findData(pid)>=0)target.setCurrentIndex(target.findData(pid));
        redraw();
    };
    category.setCurrentIndex(pid.isEmpty()?(points.isEmpty()||points.last()["drives"].toArray().isEmpty()?5:0):4);
    QObject::connect(&category,&QComboBox::currentIndexChanged,&dlg,rebuild);
    QObject::connect(&target,&QComboBox::currentIndexChanged,&dlg,redraw);
    QObject::connect(&metric,&QComboBox::currentIndexChanged,&dlg,redraw);
    rebuild();dlg.exec();
}
}
