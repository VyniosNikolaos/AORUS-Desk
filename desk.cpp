// SPDX-License-Identifier: GPL-3.0-only
#include <QtWidgets>
#include "desk_platform.h"
#include <QLocalServer>
#include <QLocalSocket>
#include <array>
#include <algorithm>
using namespace std;

static QString assets(){return QCoreApplication::applicationDirPath()+"/";}
static QString home(){
    if(QFileInfo::exists(assets()+".desk-release")&&QFileInfo::exists(assets()+"../../.desk-user-install"))
        return QDir::cleanPath(assets()+"../..")+"/";
    if(!QFileInfo::exists(assets()+".native-package"))return assets();
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)+"/aorus-desk-native/";
}
static QColor textColor,muted,teal,blue,boxColor,lineColor,baseColor,warn,subtle;
static QString col(const QColor &c){return c.name();}
static QLabel* label(QString s,int size=0,QColor color=QColor(),bool bold=false){
    auto l=new QLabel(s); l->setTextFormat(Qt::PlainText);
    QFont f=l->font();if(size) f.setPointSizeF(size);if(bold)f.setWeight(QFont::DemiBold);l->setFont(f);
    if(color.isValid())l->setStyleSheet("color:"+col(color));
    return l;
}
static QPushButton* button(const QString &title,bool primary=false){
    auto b=new QPushButton(title);
    if(primary)b->setObjectName("primary");
    b->setCursor(Qt::PointingHandCursor);
    return b;
}
static QFrame *box(){
    auto f=new QFrame; f->setObjectName("panel");return f;
}
static QFrame *line(){
    auto f=new QFrame;f->setFixedHeight(1);f->setStyleSheet("background:"+col(lineColor));return f;
}
static void clearLayout(QLayout *l){
    while(auto *i=l->takeAt(0)){delete i->widget();delete i;}
}
static QString num(QJsonValue v,const QString& unit, double scale=1, int dec=0){
    if(!v.isDouble())return "Unavailable";
    return QLocale().toString(v.toDouble()/scale,'f',dec)+unit;
}
static QWidget *drive(const QJsonObject& d,QColor accent){
    auto card=box();auto *v=new QVBoxLayout(card);v->setContentsMargins(21,19,21,17);v->setSpacing(9);
    auto h=new QHBoxLayout; v->addLayout(h);
    h->addWidget(label(d["name"].toString(),16,textColor,true));h->addStretch();
    h->addWidget(label(num(d["temperature"]," °C"),12,textColor,true));
    v->addWidget(label(d["model"].toString()+"  ·  "+d["device"].toString(),9,muted));
    v->addSpacing(4);
    if(d.contains("error")){
        auto err=label(d["error"].toString(),10,warn);err->setWordWrap(true);v->addWidget(err);v->addStretch();return card;
    }
    const int used=d["percent_used"].toInt(-1);
    const int left=qBound(0,100-used,100);
    auto headline=new QHBoxLayout;v->addLayout(headline);
    headline->addWidget(label(used<0?"—":QString::number(left)+"%",32,left>10?accent:warn,true));
    auto kind=label("Estimated endurance\nremaining",10,muted);
    headline->addWidget(kind);headline->addStretch();
    auto gauge=new QProgressBar;gauge->setRange(0,100);gauge->setValue(left);
    gauge->setAccessibleName("Estimated endurance remaining on "+d["name"].toString());
    gauge->setFixedHeight(9);gauge->setTextVisible(false);
    gauge->setStyleSheet("QProgressBar {background:"+col(lineColor)+";border:none;border-radius:4px;}"
                         " QProgressBar::chunk{border-radius:4px; background:"+col(left>10?accent:warn)+";}");
    v->addWidget(gauge);gauge->setVisible(used>=0);
    v->addWidget(label(num(d["percent_used"],"% used")+"  ·  "+num(d["avail_spare"],"% spare capacity"),9,muted));
    v->addSpacing(4);v->addWidget(line());v->addSpacing(3);
    auto stats=new QGridLayout;stats->setVerticalSpacing(9);v->addLayout(stats);
    auto row=[&](QString title,QString val){int i=stats->rowCount();stats->addWidget(label(title,10,muted),i,0);
        stats->addWidget(label(val,10,textColor,true),i,1,Qt::AlignRight);};
    row("Data written",num(d["total_data_written"]," TB",1e12,2));
    row("Data read",num(d["total_data_read"]," TB",1e12,2));
    row("Power-on hours",num(d["hours"]," h"));
    row("Media errors",num(d["media_errors"],""));
    v->addSpacing(3);v->addWidget(line());v->addSpacing(3);
    QStringList warnings;
    for(auto x:d["warnings"].toArray()) warnings<<x.toString();
    if(d["media_errors"].toDouble()>0)warnings<<"Media errors recorded";
    if(used>=100)warnings<<"Rated endurance consumed";
    else if(left<=10)warnings<<"Low remaining endurance";
    auto health=label(warnings.empty()?"✓  No critical SMART warnings":warnings.join(" · "),10,warnings.empty()?teal:warn,true);
    health->setWordWrap(true);v->addWidget(health);
    const auto t=QDateTime::fromSecsSinceEpoch(d["updated"].toInteger()).toLocalTime();
    auto time=label(QString(d["refreshed"].toBool()?"Read ":"Cached ")+t.toString("dd MMM  ·  HH:mm:ss"),9,muted);
    v->addWidget(time);time->setVisible(d["updated"].toInteger()>0);v->addStretch();
    return card;
}
class Storage:public QWidget{
    QHBoxLayout *cards;
    QPushButton *refresh;
    QLabel* state;
    QProcess *reader;
    bool visited=false;
    void showEvent(QShowEvent *event)override{
        QWidget::showEvent(event);
        if(!visited){visited=true;read();}
    }
    void read(){
        if(reader->state()!=QProcess::NotRunning)return;
        refresh->setEnabled(false);state->setText("Reading NVMe SMART…");
        reader->start("/usr/bin/python3",{"-I",assets()+"endurance.py"});
    }
public:
    Storage(){
        auto v=new QVBoxLayout(this);v->setContentsMargins(0,17,0,0);v->setSpacing(12);
        auto h=new QHBoxLayout;v->addLayout(h);
        state=label("NVMe health",10,muted);h->addWidget(state);h->addStretch();
        refresh=button("Refresh");h->addWidget(refresh);
        cards=new QHBoxLayout;cards->setSpacing(16);v->addLayout(cards,1);
        auto note=label("The percentage estimates remaining write endurance. A drive can fail earlier or keep working beyond 0%. Spare capacity measures reserve blocks. Neither figure measures free disk space.",10,muted);
        note->setWordWrap(true);v->addWidget(note);
        reader=new QProcess(this);
        connect(refresh,&QPushButton::clicked,this,[this]{read();});
        connect(reader,&QProcess::errorOccurred,this,[this](QProcess::ProcessError){
            state->setText("Could not start the SMART reader.");refresh->setEnabled(true);});
        connect(reader,&QProcess::finished,this,[this](int rc,QProcess::ExitStatus){
            refresh->setEnabled(true);
            auto rows=QJsonDocument::fromJson(reader->readAllStandardOutput()).array();
            if(rc || rows.empty()){
                state->setText(cards->count()?"Stale readings   ·   Check UDisks and retry.":"No fresh data. Check UDisks and try again.");
                state->setToolTip(QString::fromUtf8(reader->readAllStandardError()).right(200));return;
            }
            clearLayout(cards);
            for(auto item:rows)cards->addWidget(drive(item.toObject(),item.toObject()["name"]=="Linux"?teal:blue),1);
            state->setToolTip("");
            state->setText(QString("NVMe SMART   /   %1 internal drive%2").arg(rows.size()).arg(rows.size()==1?"":"s"));
        });
    }
    ~Storage() override{if(reader->state()!=QProcess::NotRunning){reader->kill();reader->waitForFinished(600);}}
};
static QList<QColor> swatches={"#ff0000","#00ff00","#ffff00","#0000ff","#ffa500","#800080","#ffffff"};
static QStringList colorNames={"Red","Green","Yellow","Blue","Orange","Purple","White"};
static QStringList effects={"Static","Pulse","Rainbow wave","Cycle","RGB","RGB pulse","RGB wave"};
struct Look{
    int mode=1,speed=5,power=25,tint=1;
    array<QColor,3> zones={QColor("#00c7aa"),QColor("#517dee"),QColor("#a151de")};
};
static QColor glow(const Look& look,int zone){
    QColor c;
    if(look.mode==9)c=look.zones[zone];
    else if(look.mode>2)c=swatches[zone==0?0:zone==1?1:3];
    else c=swatches[look.tint-1];
    if(!look.power)return QColor("#444c54");
    return c.darker(qRound(100.0/(0.30+0.70*look.power/50.0)));
}
class Preview:public QWidget{
public:
    Look data[2];int active=0;
    Preview(){setMinimumHeight(174);setMinimumWidth(255);}
    void paintEvent(QPaintEvent*) override{
        QPainter p(this);p.setRenderHint(QPainter::Antialiasing);
        const double scale=min(width()/300.,height()/188.);
        p.translate((width()-300*scale)/2.,(height()-188*scale)/2.);p.scale(scale,scale);
        p.setPen(QPen(QColor("#697580"),1.1));p.setBrush(QColor("#1c222b"));
        p.drawRoundedRect(QRectF(8,28,284,152),10,10);
        QLinearGradient bar(21,0,278,0);
        for(int i=0;i<3;i++)bar.setColorAt(.5*i,glow(data[1],i));
        p.setPen(Qt::NoPen);p.setBrush(bar);p.drawRoundedRect(QRectF(21,16,258,6),3,3);
        p.setOpacity(active==0?1.0:.5);
        for(int row=0;row<6;row++){
            for(int c=0;c<16;c++){
                if(row==5 && c>3 && c<11)continue;
                int zone=c<5?0:c<11?1:2;
                QColor k=glow(data[0],zone);
                p.setPen(QPen(k,1.35));p.setBrush(k.darker(420));
                p.drawRoundedRect(QRectF(23+c*16,43+row*14,row==5&&c==3?125:13,row==0?8:11),2,2);
            }
        }
        p.setOpacity(1);p.setPen(QPen(QColor("#495563"),1));p.setBrush(QColor("#222b35"));
        p.drawRoundedRect(QRectF(98,134,95,37),4,4);
        p.setPen(QPen(teal,2));p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(active?QRectF(15,10,270,18):QRectF(17,35,267,95),5,5);
    }
};
static QString describe(QJsonArray row){
    if(row.size()<6)return "Not read";
    int mode=row[1].toInt(),power=row[3].toInt();
    if(mode==9)return "Custom zones";
    if(power==0)return "Off";
    if(mode<1||mode>7||power>50)return "Device preset "+QString::number(mode);
    auto s=effects[mode-1];
    int tint=row[4].toInt();
    if(mode<=2 && tint>=1 && tint<=7)s+=" · "+colorNames[tint-1];
    return s+" · "+QString::number(power*2)+"%";
}
class Lighting:public QWidget{
    Preview* preview;
    QComboBox *target,*effect,*color;
    QLabel *powerLabel,*status,*values[2],*hueLabel,*hint,*speedLabel;
    QPushButton *connectBtn,*refresh,*apply,*off,*zone[3];
    QSlider *brightness,*speed;
    QProcess *helper;
    QJsonArray rows;
    QStackedWidget* tintPage;
    bool connected=false,loading=false;
    int pending=-1;
    Look& look(){return preview->data[target->currentIndex()];}
    void message(const QString& s,bool alert=false){
        status->setText(s);status->setStyleSheet("color:"+col(alert?warn:muted));
    }
    void enable(bool busy){
        apply->setEnabled(connected&&!busy);refresh->setEnabled(connected&&!busy);
        connectBtn->setEnabled(!busy && deskplatform::board().verified() && QFileInfo::exists("/usr/bin/pkexec"));
        connectBtn->setText(connected?"Disconnect":"Connect lighting");
        target->setEnabled(!busy);effect->setEnabled(!busy);tintPage->setEnabled(!busy);brightness->setEnabled(!busy);off->setEnabled(!busy);
        speed->setEnabled(!busy&&look().mode>1&&look().mode!=9);
    }
    void showLook(){
        loading=true;
        const int idx=target->currentIndex();preview->active=idx;
        auto& d=look();
        if(idx==0&&effect->count()==7)effect->addItem("Custom zones");
        if(idx==1&&effect->count()>7)effect->removeItem(7);
        effect->setCurrentIndex(d.mode==9?7:d.mode-1);
        color->setCurrentIndex(d.tint-1);
        brightness->setValue(d.power);powerLabel->setText(QString::number(d.power*2)+"%");
        speed->setValue(11-d.speed);
        speed->setEnabled(d.mode>1 && d.mode!=9);
        speedLabel->setText(d.mode>1 && d.mode!=9?QString::number(11-d.speed)+" / 10":"—");
        tintPage->setCurrentIndex(d.mode==9?1:d.mode<=2?0:2);
        hueLabel->setText(d.mode==9?"Zones":"Colour");
        for(int i=0;i<3;i++){
            const auto c=d.zones[i];
            zone[i]->setStyleSheet("QPushButton{background:"+c.name()+";color:"+(c.lightnessF()>.55||c.green()>168?QString("#101419"):QString("#ffffff"))+";border:1px solid "+col(lineColor)+";padding:6px;}");
            zone[i]->setToolTip(c.name());
        }
        apply->setText(idx==0?"Apply to keyboard":"Apply to exterior");
        hint->setText(idx==0?"Custom zones let you pick three colours.":"The rear light bar is one device. The logo has no separate control here.");
        preview->update();loading=false;
    }
    void edit(){
        if(loading)return;
        auto& d=look();
        d.mode=effect->currentIndex()==7?9:effect->currentIndex()+1;
        d.power=brightness->value();d.speed=11-speed->value();d.tint=color->currentIndex()+1;
        showLook();
        if(connected)message("Preview only. Apply to change the selected lights.");
    }
    void loadState(){
        for(int i=0;i<2;i++){
            const auto r=rows[i].toArray();
            int mode=r[1].toInt();
            if((mode>=1&&mode<=7)||(!i&&mode==9))preview->data[i].mode=mode;
            preview->data[i].speed=qBound(1,r[2].toInt(),10);
            preview->data[i].power=qBound(0,r[3].toInt(),50);
            preview->data[i].tint=qBound(1,r[4].toInt(),7);
        }
        bool valid=true;
        for(int i=0;i<3;i++){
            auto z=rows[2+i].toArray();
            if(z[0].toInt()!=3+i || z[4].toInt()>50){valid=false;break;}
        }
        if(valid){
            for(int i=0;i<3;i++){
                auto z=rows[2+i].toArray();
                preview->data[0].zones[i]=QColor(z[1].toInt(),z[2].toInt(),z[3].toInt());
            }
            if(preview->data[0].mode==9)preview->data[0].power=rows[2].toArray()[4].toInt();
        }
    }
    void answer(){
        while(helper->canReadLine()){
            auto line=helper->readLine();
            auto result=QJsonDocument::fromJson(line).array();
            if(result.size()!=5||!std::all_of(result.begin(),result.end(),[](auto v){return v.toArray().size()==6;}))continue;
            rows=result;connected=true;
            for(int i=0;i<2;i++)values[i]->setText(describe(rows[i].toArray()));
            if(pending<0){
                loadState();message("Connected. Changes stay in preview until you apply them.");
            }else{
                auto d=preview->data[pending];auto r=rows[pending].toArray();
                bool matched=r[1].toInt()==d.mode&&r[3].toInt()==d.power&&(d.mode>2||r[4].toInt()==d.tint)
                    &&(d.mode<=1||r[2].toInt()==d.speed);
                if(d.mode==9){
                    matched=r[1].toInt()==d.mode;
                    for(int i=0;i<3;i++){
                        auto z=rows[2+i].toArray();QColor c=d.zones[i];
                        matched&=z[0].toInt()==3+i&&z[1].toInt()==c.red()&&z[2].toInt()==c.green()&&z[3].toInt()==c.blue()&&z[4].toInt()==d.power;
                    }
                    if(matched)values[0]->setText("Custom zones · "+QString::number(2*d.power)+"%");
                }
                message(matched?"The controller confirmed the new settings.":"Sent, but the reported settings differ. Check the lights and read again.",!matched);
            }
            pending=-1;showLook();enable(false);
        }
    }
    void send(){
        if(!connected)return;
        auto& d=look();pending=target->currentIndex();
        QString cmd;
        if(!pending && d.mode==9){
            cmd="zones "+QString::number(d.power);
            for(auto c:d.zones)cmd+=QString(" %1 %2 %3").arg(c.red()).arg(c.green()).arg(c.blue());
        }else{
            cmd=QString("%1 %2 %3 %4 %5").arg(pending?"exterior":"keyboard").arg(d.mode).arg(d.speed).arg(d.power).arg(d.tint);
        }
        enable(true);message("Applying and checking the controller…");
        helper->write((cmd+"\n").toLatin1());
    }
public:
    Lighting(){
        auto all=new QVBoxLayout(this);all->setSpacing(13);all->setContentsMargins(0,17,0,0);
        auto top=new QHBoxLayout;all->addLayout(top);
        connectBtn=button("Connect lighting");refresh=button("Read again");
        top->addWidget(label("AORUS 16X   /   RGB lighting",11,textColor,true));top->addStretch();
        top->addWidget(refresh);top->addWidget(connectBtn);
        auto body=new QHBoxLayout;body->setSpacing(15);all->addLayout(body,1);
        auto left=box();auto right=box();body->addWidget(left,9);body->addWidget(right,11);
        auto side=new QVBoxLayout(left);side->setContentsMargins(16,16,16,16);side->setSpacing(8);
        side->addWidget(label("PREVIEW",9,muted,true));
        preview=new Preview;side->addWidget(preview,1);side->addWidget(line());
        for(int i=0;i<2;i++){
            side->addWidget(label(i?"Exterior light bar":"Keyboard",10,textColor,true));
            values[i]=label("Not read",10,muted);side->addWidget(values[i]);
        }
        auto form=new QVBoxLayout(right);form->setContentsMargins(19,18,19,17);form->setSpacing(11);
        target=new QComboBox;target->addItems({"Keyboard","Exterior light bar"});
        effect=new QComboBox;effect->addItems(effects);
        color=new QComboBox;
        for(int i=0;i<7;i++){QPixmap px(20,20);px.fill(swatches[i]);color->addItem(QIcon(px),colorNames[i]);}
        auto grid=new QGridLayout;form->addLayout(grid);grid->setHorizontalSpacing(12);grid->setVerticalSpacing(12);grid->setColumnStretch(1,1);
        grid->addWidget(label("Device",10,muted),0,0);grid->addWidget(target,0,1);
        grid->addWidget(label("Effect",10,muted),1,0);grid->addWidget(effect,1,1);
        hueLabel=label("Colour",10,muted);grid->addWidget(hueLabel,2,0);
        tintPage=new QStackedWidget;grid->addWidget(tintPage,2,1);tintPage->addWidget(color);
        auto selectors=new QWidget;auto g=new QHBoxLayout(selectors);g->setContentsMargins(0,0,0,0);
        for(int i=0;i<3;i++){
            zone[i]=button(QStringList{"Left","Middle","Right"}[i]);g->addWidget(zone[i]);
            connect(zone[i],&QPushButton::clicked,this,[this,i]{
                auto c=QColorDialog::getColor(look().zones[i],this,"Choose a zone colour");
                if(c.isValid()){look().zones[i]=c;edit();}
            });
        }
        tintPage->addWidget(selectors);tintPage->addWidget(label("Automatic",10,muted));tintPage->setFixedHeight(40);
        brightness=new QSlider(Qt::Horizontal);brightness->setRange(0,50);brightness->setAccessibleName("Brightness in steps of two percent");
        speed=new QSlider(Qt::Horizontal);speed->setRange(1,10);speed->setAccessibleName("Effect speed");
        powerLabel=label("50%",10,textColor,true);speedLabel=label("—",10,textColor,true);
        for(auto *value:{powerLabel,speedLabel}){
            value->setMinimumWidth(75);value->setAlignment(Qt::AlignRight|Qt::AlignVCenter);
        }
        for(int i=0;i<2;i++){
            auto h=new QHBoxLayout;form->addLayout(h);
            h->addWidget(label(i?"Effect speed":"Brightness",10,muted));h->addStretch();h->addWidget(i?speedLabel:powerLabel);
            form->addWidget(i?speed:brightness);
        }
        hint=label("",9,muted);hint->setWordWrap(true);hint->setMinimumHeight(36);form->addWidget(hint);
        form->addStretch();
        auto bottom=new QHBoxLayout;form->addLayout(bottom);off=button("Set to 0%");apply=button("Apply to keyboard",true);
        bottom->addWidget(off);bottom->addStretch();bottom->addWidget(apply);
        status=label("Connect to read both controllers. KDE may ask for your password.",10,muted);
        status->setMinimumHeight(32);status->setWordWrap(true);all->addWidget(status);
        helper=new QProcess(this);pending=-1;
        connect(target,&QComboBox::currentIndexChanged,this,[this]{showLook();});
        for(auto c:{color,effect})connect(c,&QComboBox::currentIndexChanged,this,[this]{edit();});
        for(auto s:{brightness,speed})connect(s,&QSlider::valueChanged,this,[this]{edit();});
        connect(off,&QPushButton::clicked,this,[this]{brightness->setValue(0);});
        connect(apply,&QPushButton::clicked,this,[this]{send();});
        connect(refresh,&QPushButton::clicked,this,[this]{pending=-1;enable(true);message("Reading both controllers…");helper->write("read\n");});
        connect(connectBtn,&QPushButton::clicked,this,[this]{
            if(connected){helper->write("exit\n");helper->closeWriteChannel();enable(true);return;}
            message("Waiting for authorization and controller readback…");enable(true);
            helper->start("/usr/bin/pkexec",{"--disable-internal-agent",assets()+"aorus-led-control","--session"});
        });
        connect(helper,&QProcess::readyReadStandardOutput,this,[this]{answer();});
        connect(helper,&QProcess::errorOccurred,this,[this](QProcess::ProcessError e){
            if(e==QProcess::FailedToStart){connected=false;message("Could not start KDE authorization.",true);enable(false);}
        });
        connect(helper,&QProcess::finished,this,[this](int rc,QProcess::ExitStatus exit){
            connected=false;pending=-1;enable(false);
            auto text=QString::fromUtf8(helper->readAllStandardError()).trimmed();
            const bool failed=rc || exit!=QProcess::NormalExit;
            if(failed)message(text.isEmpty()?"Authorization cancelled or device unavailable.":text.right(155),true);
            else message("Disconnected. Connect again to refresh or apply lighting.");
            for(auto *v:values)v->setText("Disconnected");
        });
        showLook();enable(false);
        if(!connectBtn->isEnabled())message("Preview only. Connecting requires the verified ASG firmware, matching controllers and polkit.");
    }
    ~Lighting() override{
        if(helper->state()!=QProcess::NotRunning){
            helper->disconnect(this);helper->closeWriteChannel();
            if(!helper->waitForFinished(1800)){helper->terminate();helper->waitForFinished(300);}
        }
    }
};
#include "cooling.h"
#include "overview.h"
#include "sampling.h"
#include "resources.h"
#include "curve.h"
#include "power_page.h"
#include "components.h"
#ifdef DESK_TEST
#include "tests/cooling-tests.h"
#include "tests/zram-tests.h"
#include "tests/resource-tests.h"
#include "tests/curve-tests.h"
#include "tests/power-tests.h"
#endif
int main(int argc,char** argv){
#ifndef DESK_TEST
    if(argc>1 && (QByteArray(argv[1])=="--review-file"||QByteArray(argv[1])=="--archive-profile")){
        QCoreApplication cli(argc,argv);return curves::offlineTool(cli.arguments());
    }
#endif
    QApplication app(argc,argv);
    app.setApplicationName("AORUS Desk");
    app.setApplicationVersion("4.5.1");
    auto args=app.arguments();
    if(args.contains("--version")){puts("AORUS Desk 4.5.1");return 0;}
    const bool reviewComfort=args.size()==2 && args.at(1)=="--review-comfort";
    QByteArray requested=args.contains("--resources")?"resources":args.contains("--gpu")?"gpu":args.contains("--processes")?"processes":args.contains("--zram")?"zram":reviewComfort?"power":args.contains("--lighting")?"lighting":args.contains("--tray")?"tray":
        args.contains("--power")?"power":args.contains("--profiles")?"profiles":args.contains("--review")?"review":
        args.contains("--curve")?"curve":args.contains("--cooling")?"cooling":args.contains("--health")?"health":"overview";
#ifndef DESK_TEST
    QLocalServer server;
    const auto runtime=QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if(!runtime.isEmpty()){
        const auto endpoint=runtime+"/local.aorus-desk-2";
        // Qt can rename a permission-restricted socket over an existing path.
        // Serialize the initial connection check and only bind if nobody owns it.
        QLockFile launchLock(endpoint+".lock");
        if(!launchLock.tryLock(2500))return 1;
        QLocalSocket client;client.connectToServer(endpoint);
        if(client.waitForConnected(700)){
            auto message=requested+'\n';
            if(client.write(message)!=message.size())return 1;
            if(client.bytesToWrite() && !client.waitForBytesWritten(1000))return 1;
            client.disconnectFromServer();return 0;
        }
        if(client.error()==QLocalSocket::ConnectionRefusedError)
            QLocalServer::removeServer(endpoint);
        else if(client.error()!=QLocalSocket::ServerNotFoundError)return 1;
        server.setSocketOptions(QLocalServer::UserAccessOption);
        if(!server.listen(endpoint))return 1;
    }
#endif
    app.setDesktopFileName("local.aorus-desk");
    app.setWindowIcon(QIcon(assets()+"aorus-desk.svg"));
    const bool dark=app.palette().color(QPalette::Window).lightnessF()<0.5
#ifdef DESK_TEST
        || qEnvironmentVariableIsSet("DESK_DARK")
#endif
    ;
    textColor=dark?"#ecf2f6":"#13253b";muted=dark?"#b1bece":"#50647a";
    teal=dark?"#60dec2":"#08755f";blue=dark?"#8eafff":"#245cc0";
    lineColor=dark?"#364451":"#dce4ec";boxColor=dark?"#202a34":"#ffffff";
    baseColor=dark?"#171f27":"#f2f6f9";warn=dark?"#ffbb7a":"#a44400";subtle=dark?"#31404f":"#e7f0f8";
    auto pal=app.palette();pal.setColor(QPalette::Window,baseColor);pal.setColor(QPalette::Text,textColor);
    pal.setColor(QPalette::WindowText,textColor);pal.setColor(QPalette::Base,boxColor);
    pal.setColor(QPalette::Button,boxColor);pal.setColor(QPalette::ButtonText,textColor);
    pal.setColor(QPalette::Highlight,teal);pal.setColor(QPalette::HighlightedText,dark?QColor("#102722"):QColor("#ffffff"));
    app.setPalette(pal);
    QString css=R"CSS(
    QFrame#panel {background:%1;border:1px solid %2;border-radius:14px;}
    QTabWidget::pane {border:0;}
    QTabBar::tab {color:%4;background:transparent;padding:10px 14px;border:0;border-bottom:3px solid transparent;}
    QTabBar::tab:selected {color:%5;border-bottom-color:%5;font-weight:600;}
    QTabBar::tab:hover {background:%6;}
    QPushButton,QComboBox {background:%1;border:1px solid %2;border-radius:7px;padding:7px 12px;color:%3;}
    QPushButton:hover,QComboBox:hover {background:%6;border-color:%5;}
    QPushButton:focus,QComboBox:focus {border:1px solid %5;}
    QPushButton#primary {background:%5;color:%7;border-color:%5;font-weight:600;}
    QPushButton#primary:hover {background:%8;}
    QPushButton:disabled,QPushButton#primary:disabled {background:%6;color:%4;border:1px solid %2;font-weight:400;}
    QComboBox::drop-down{border:none;width:28px;}
    QComboBox::down-arrow{image:url("%9");width:13px;height:8px;}
    QSlider::groove:horizontal{height:5px;border-radius:2px;background:%2;}
    QSlider::sub-page:horizontal{background:%5;border-radius:2px;}
    QSlider::handle:horizontal{background:%5;border:1px solid %1;border-radius:8px;width:15px;margin:-6px 0;}
    QSlider::handle:horizontal:disabled,QSlider::sub-page:horizontal:disabled{background:%2;}
    )CSS";
    app.setStyleSheet(css.arg(col(boxColor),col(lineColor),col(textColor),col(muted),col(teal),col(subtle),dark?"#11282b":"#ffffff",col(blue),assets()+"chevron.svg"));
    QWidget window; window.setWindowTitle("AORUS Desk 4.5.1");
    auto main=new QVBoxLayout(&window);main->setContentsMargins(25,21,25,18);main->setSpacing(13);
    auto top=new QHBoxLayout;main->addLayout(top);
    auto icon=new QLabel;icon->setPixmap(app.windowIcon().pixmap(38,38));top->addWidget(icon);
    top->addSpacing(5);top->addWidget(label("AORUS Desk",19,textColor,true));
    top->addWidget(label("4.5.1",11,teal,true));top->addStretch();
#ifdef DESK_TEST
    QTemporaryDir preferences;
    if(!preferences.isValid())return 1;
    const auto settingsFile=preferences.filePath("monitoring.ini");
    const auto intervalFile=preferences.filePath("hdd-interval");
    {QFile f(intervalFile);if(!f.open(QIODevice::WriteOnly)||f.write("30")!=2)return 1;}
#else
    const auto settingsFile=QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation)+"/monitoring.ini";
    const auto intervalFile=QStringLiteral("/var/lib/aorus-desk/hdd-interval");
#endif
    Sampling sampling(top,settingsFile,intervalFile);
    auto components=button("Components");top->addWidget(components);
    const auto board=deskplatform::board();
    auto model=button(board.family()?QString::fromStdString(board.product):"Compatibility");
    model->setToolTip("Check hardware compatibility and optional components");
    top->addWidget(model);
    QObject::connect(model,&QPushButton::clicked,&window,[&window,board]{
        const bool auth=QFileInfo::exists("/usr/bin/pkexec");
        const auto power=board.verified()&&powerplan::supportedBins&&auth;
        QStringList rows;
        rows<< (board.family()?QString::fromStdString(board.product):QString("Other or unidentified laptop"));
        rows<<"Monitoring and offline editing use the available Linux sensors and local files.";
        rows<<(deskplatform::hasDriver()?"Fans · monitoring driver detected":
                board.verified()?"Fans · optional FF2 driver missing. See driver/README.md.":
                "Fans · no firmware access for this board or firmware.");
        rows<<(power?"Power · candidate layout. The helper also checks Intel P-state, AC and existing limits.":
                     "Power · preview only. Requires verified ASG firmware, the supported CPU layout and polkit.");
        rows<<(board.verified()&&auth?"Lighting · controller identity checked on connection.":
                                       "Lighting · preview only.");
        rows<<(QFileInfo::exists("/var/lib/aorus-desk/hdd-interval")?"USB temperatures · reader configured":
                                                                  "USB temperatures · optional reader absent");
        rows<<"Try Fan curve → Files → Open example to explore the editor without hardware.";
        QMessageBox info(QMessageBox::Information,"Device compatibility",rows.join("\n\n"),QMessageBox::Ok,&window);
        info.setTextFormat(Qt::PlainText);info.exec();
    });
    auto tab=new QTabWidget;tab->setDocumentMode(true);auto storage=new Storage;auto lighting=new Lighting;
    auto coolingPage=new cooling::Page(true,sampling.refreshMs());
    sampling.connectTo(coolingPage);
    auto overview=new cooling::Overview;
    auto zram=new cooling::ZramPage;
    coolingPage->setSwapView(zram);
    coolingPage->setInspector([tab,overview](const cooling::Reading& s){
        overview->inspect(s);tab->setCurrentWidget(overview);
    });
    QObject::connect(components,&QPushButton::clicked,&window,[&window,coolingPage]{
        DeskComponents dialog(&window,true,[coolingPage](double stamp){
            auto samples=coolingPage->recentSamples();
            for(auto i=samples.crbegin();i!=samples.crend();++i)
                if(i->value("psys_stamp").toDouble(-1)==stamp)return i->value("psys_status").toString();
            return QString();
        });
        dialog.exec();
    });
    auto curvePage=new curves::Page([coolingPage]{return coolingPage->recentSamples();});
    auto powerPage=new powerplan::Page;
    auto resources=new insights::Resources(settingsFile);
    resources->guardedCpu=[](int i){return powerplan::supportedBins&&powerplan::protectedCpu(i);};
    resources->rate=[&sampling](QString key){return sampling.seconds(key);};
    zram->groupSeconds=[&sampling]{return sampling.seconds("groups");};
    if(reviewComfort)powerPage->reviewComfort();
    coolingPage->setObserver([curvePage,powerPage,overview,resources,&sampling,&window,coolingPage](const QJsonObject& s,bool stale){
        overview->observe(s,stale);
        auto energySample=s;
        if(!stale&&s["gpu_runtime_after"]=="active"){
            auto watts=resources->sampledWatts(s["boot_s"].toDouble());
            if(watts.isDouble())energySample["sampled_rtx_w"]=watts;
        }
        powerPage->observe(energySample,stale);
#ifndef DESK_TEST
        sampling.context(!window.isVisible()||window.isMinimized(),!stale&&s["ac_online"].toInt(-1)==0,
                         coolingPage->capturing()||powerPage->timingTrial());
#endif
        resources->observe(s,stale,powerPage->measuredProfile(s));
        return curvePage->observe(s,stale);
    });
    window.installEventFilter(curvePage);
    tab->addTab(overview,"Overview");tab->addTab(zram,"ZRAM");tab->addTab(resources,"Resources");tab->addTab(storage,"SSD health");tab->addTab(lighting,"Lighting");
    tab->addTab(coolingPage,"Cooling");tab->addTab(powerPage,"Power");tab->addTab(curvePage,"Fan curve");main->addWidget(tab,1);
    window.resize(975,736);
    QMenu menu;
    QSystemTrayIcon tray(app.windowIcon());
    auto present=[&](QByteArray page){
        if(page=="resources"||page=="gpu"||page=="processes"){
            resources->select(page=="resources"?QString("timeline"):QString::fromLatin1(page));
            tab->setCurrentWidget(resources);
        }
        else if(page=="lighting")tab->setCurrentWidget(lighting);
        else if(page=="overview")tab->setCurrentWidget(overview);
        else if(page=="zram")tab->setCurrentWidget(zram);
        else if(page=="power")tab->setCurrentWidget(powerPage);
        else if(page=="curve"||page=="profiles"||page=="review")tab->setCurrentWidget(curvePage);
        else if(page=="health")tab->setCurrentWidget(storage);
        else tab->setCurrentWidget(coolingPage);
        if(page=="tray" && tray.isVisible()){window.hide();return;}
        window.showNormal();window.raise();window.activateWindow();
        if(page=="profiles")QTimer::singleShot(0,curvePage,&curves::Page::presentLibrary);
        if(page=="review")QTimer::singleShot(0,curvePage,&curves::Page::showReview);
    };
#ifndef DESK_TEST
    QObject::connect(&server,&QLocalServer::newConnection,&window,[&]{
        while(auto client=server.nextPendingConnection()){
            client->setReadBufferSize(64);
            auto receive=[&,client]{
                if(!client->canReadLine())return;
                auto page=client->readLine().trimmed();
                if(page=="resources"||page=="gpu"||page=="processes"||page=="overview"||page=="zram"||page=="health"||page=="cooling"||page=="curve"||page=="lighting"||page=="tray"||
                   page=="profiles"||page=="power"||page=="review")present(page);
                client->deleteLater();
            };
            QObject::connect(client,&QLocalSocket::readyRead,&window,receive);
            QTimer::singleShot(1500,client,&QObject::deleteLater);receive();
        }
    });
    if(QSystemTrayIcon::isSystemTrayAvailable()){
        auto hide=button("Hide to tray");top->addSpacing(9);top->addWidget(hide);
        QObject::connect(hide,&QPushButton::clicked,&window,&QWidget::hide);
        auto status=menu.addAction("AORUS Desk 4.5.1");status->setEnabled(false);
        auto thermalStatus=menu.addAction(QString());thermalStatus->setEnabled(false);thermalStatus->setVisible(false);
        auto referenceStatus=menu.addAction(QString(),&window,[&]{present("review");});
        referenceStatus->setVisible(false);menu.addSeparator();
        menu.addAction("Overview",&window,[&]{present("overview");});
        menu.addAction("Resources",&window,[&]{present("resources");});
        menu.addAction("GPU and VRAM",&window,[&]{present("gpu");});
        menu.addAction("Processes",&window,[&]{present("processes");});
        menu.addAction("ZRAM",&window,[&]{present("zram");});
        menu.addAction("Cooling",&window,[&]{present("cooling");});
        powerPage->addMenu(menu,[&]{present("power");});
        menu.addAction("Offline fan curve",&window,[&]{present("curve");});
        menu.addAction("Fan profiles",&window,[&]{present("profiles");});
        menu.addAction("Review fan curve",&window,[&]{present("review");});
        menu.addAction("SSD health",&window,[&]{present("health");});
        menu.addAction("Lighting",&window,[&]{present("lighting");});
        menu.addSeparator();menu.addAction("Quit AORUS Desk",&window,[&]{
            if(QApplication::activeModalWidget())return;
            if(window.close())app.quit();
        });
        tray.setContextMenu(&menu);tray.setToolTip("AORUS Desk");tray.show();
        QObject::connect(&tray,&QSystemTrayIcon::activated,&window,[&](QSystemTrayIcon::ActivationReason why){
            if(why==QSystemTrayIcon::Trigger || why==QSystemTrayIcon::DoubleClick)present("cooling");
        });
        coolingPage->setTray([&,status,thermalStatus,referenceStatus](const deskTray::Display& info){
            tray.setToolTip(info.tooltip());
            status->setText(info.readings);
            thermalStatus->setText(info.thermal);thermalStatus->setVisible(!info.thermal.isEmpty());
            referenceStatus->setText(info.reference+"   ·   Review…");
            referenceStatus->setVisible(!info.reference.isEmpty());
        });
    }
#endif
    present(requested);
#ifdef DESK_TEST
    if(qEnvironmentVariableIsSet("DESK_INTERVAL_TEST")){
        tab->setCurrentWidget(overview);
        QTimer::singleShot(1500,&window,[&]{cooling::CoolingTests::timing(window,sampling,*coolingPage);});
        return app.exec();
    }
    QTimer::singleShot(std::max(2400,qEnvironmentVariableIntValue("DESK_WAIT_MS")),&window,[&]{
        window.grab().save("drive.png");
        tab->setCurrentWidget(lighting);
        auto controls=lighting->findChildren<QComboBox*>();
        controls[1]->setCurrentIndex(7);
        QTimer::singleShot(250,&window,[&]{
            window.grab().save("zones.png");
            auto c=lighting->findChildren<QComboBox*>(); c[0]->setCurrentIndex(1);
            c[1]->setCurrentIndex(1);c[2]->setCurrentIndex(5);
            window.grab().save("bar.png");
            auto sliders=lighting->findChildren<QSlider*>(); sliders[0]->setValue(0);
            c[0]->setCurrentIndex(0);
            if(c[1]->currentIndex()!=7 || sliders[0]->value()!=25){app.exit(1);return;}
            tab->setCurrentWidget(overview);
            QCoreApplication::processEvents();window.grab().save("overview.png");
            cooling::OverviewTests::run(*overview);
            tab->setCurrentWidget(zram);
            cooling::ZramTests::run(window,*zram);
            tab->setCurrentWidget(resources);
            insights::ResourceTests::run(window,*resources,sampling);
            tab->setCurrentWidget(overview);
            cooling::CoolingTests::rates(sampling,*coolingPage,settingsFile,intervalFile);
            tab->setCurrentWidget(powerPage);
            powerplan::PowerTests::run(window,*powerPage);
            tab->setCurrentWidget(curvePage);
            QTimer::singleShot(200,&window,[&]{
                curves::CurveTests::run(window,*curvePage);
                tab->setCurrentWidget(coolingPage);
                QTimer::singleShot(250,&window,[&]{cooling::CoolingTests::run(window,*coolingPage,*overview,*tab);});
            });
        });
    });
#endif
    return app.exec();
}
