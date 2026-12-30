// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "curve_data.h"

namespace curves {
class Plot final : public QWidget {
    const Document& doc;
    const int& selected;
    bool dragging=false;
    int nearPoint(const QPointF& pt) const {
        qreal best=15;
        int target=-1;
        for(int i=0;i<doc.rows();i++){
            const double d=QLineF(at(doc.draft[i]),pt).length();
            if(d<best || (d==best && i==selected)){target=i;best=d;}
        }
        return target;
    }
    void movePoint(const QPointF& p){
        auto r=area();
        change({qRound(100*(p.x()-r.left())/r.width()),qRound(MaxDuty*(r.bottom()-p.y())/r.height())});
    }
    QRectF area()const{return QRectF(rect()).adjusted(40,18,-20,-34);}
public:
    std::function<void(int)> begin;
    std::function<void(Point)> change;
    std::function<void()> finish;
    Plot(const Document& d,const int& i):doc(d),selected(i){
        setMinimumSize(410,200);setMouseTracking(true);setFocusPolicy(Qt::StrongFocus);
        setAccessibleName("Shared draft curve. Use the arrow keys to move the selected point.");
    }
    QPointF at(Point pt)const{
        auto r=area();
        return {r.left()+r.width()*pt.c/100.,r.bottom()-r.height()*pt.raw/MaxDuty};
    }
    void mousePressEvent(QMouseEvent *e) override {
        if(!doc.loaded || e->button()!=Qt::LeftButton)return;
        int i=nearPoint(e->position());
        if(i<0)return;
        begin(i);dragging=true;setCursor(Qt::ClosedHandCursor);
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        if(!doc.loaded)return;
        if(dragging){movePoint(e->position());return;}
        int i=nearPoint(e->position());
        setCursor(i>=0?Qt::OpenHandCursor:Qt::ArrowCursor);
        if(i<0){QToolTip::hideText();return;}
        auto a=doc.draft[i],b=doc.resetTable()[i];
        QToolTip::showText(e->globalPosition().toPoint(),QString("Point %1   ·   %2 °C   /   %3 raw\nOriginal   %4 °C   /   %5 raw")
            .arg(i+1).arg(a.c).arg(a.raw).arg(b.c).arg(b.raw),this);
    }
    void mouseReleaseEvent(QMouseEvent* e) override {
        if(!dragging||e->button()!=Qt::LeftButton)return;
        dragging=false;finish();setCursor(Qt::OpenHandCursor);
    }
    void keyPressEvent(QKeyEvent *e) override {
        if(!doc.loaded || dragging)return QWidget::keyPressEvent(e);
        Point p=doc.draft[selected];
        switch(e->key()){
            case Qt::Key_Left: --p.c;break;
            case Qt::Key_Right: ++p.c;break;
            case Qt::Key_Up: ++p.raw;break;
            case Qt::Key_Down: --p.raw;break;
            default:return QWidget::keyPressEvent(e);
        }
        begin(selected);change(p);finish();
    }
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);p.setRenderHint(QPainter::Antialiasing);
        if(!doc.loaded){
            p.setPen(muted);p.drawText(rect(),Qt::AlignCenter,"Open a saved curve or capture a snapshot to start.");
            return;
        }
        const QRectF r=area();
        QFont f=font();f.setPointSizeF(9);p.setFont(f);
        for(int c=0;c<=100;c+=10){
            auto x=at({c,0}).x();
            p.setPen(QPen(lineColor,1));p.drawLine(QPointF(x,r.top()),QPointF(x,r.bottom()));
            p.setPen(muted);p.drawText(QRectF(x-24,r.bottom()+8,48,20),Qt::AlignCenter,QString::number(c)+(c==100?" °C":""));
        }
        for(int raw:{0,50,100,150,200,MaxDuty}){
            auto y=at({0,raw}).y();
            p.setPen(QPen(lineColor,1));p.drawLine(QPointF(r.left(),y),QPointF(r.right(),y));
            p.setPen(muted);p.drawText(QRectF(0,y-10,30,20),Qt::AlignVCenter|Qt::AlignRight,QString::number(raw));
        }
        auto trace=[&](const Table& t){
            QPainterPath path(at({0,t.front().raw}));
            for(auto pt:t)path.lineTo(at(pt));
            path.lineTo(at({100,t.back().raw}));
            return path;
        };
        auto draft=trace(doc.draft),fill=draft;
        fill.lineTo(r.bottomRight());fill.lineTo(r.bottomLeft());fill.closeSubpath();
        QColor top=teal,low=teal;top.setAlpha(63);low.setAlpha(4);
        QLinearGradient g(r.topLeft(),r.bottomLeft());g.setColorAt(0,top);g.setColorAt(1,low);
        p.fillPath(fill,g);
        QPointF dot=at(doc.draft[selected]);
        p.setPen(QPen(teal,1,Qt::DotLine));
        p.drawLine(dot,QPointF(dot.x(),r.bottom()));p.drawLine(dot,QPointF(r.left(),dot.y()));
        const auto& original=doc.resetTable();
        p.setPen(QPen(blue,2,Qt::DashLine));p.drawPath(trace(original));
        for(int i=0;i<doc.rows();i++)if(original[i]!=doc.draft[i]){
            p.setPen(QPen(blue,1.7));p.setBrush(boxColor);p.drawEllipse(at(original[i]),4.5,4.5);
        }
        p.setPen(QPen(teal,2.4,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));p.setBrush(Qt::NoBrush);
        p.drawPath(draft);
        for(int i=0;i<doc.rows();i++)if(i!=selected){
            p.setPen(QPen(teal,2));p.setBrush(boxColor);p.drawEllipse(at(doc.draft[i]),4.,4.);
        }
        p.setPen(QPen(teal,2));p.setBrush(boxColor);p.drawEllipse(dot,8,8);
        p.setPen(Qt::NoPen);p.setBrush(teal);p.drawEllipse(dot,4.5,4.5);
        f.setWeight(QFont::DemiBold);p.setFont(f);
        QString value=QString("%1 °C  ·  %2").arg(doc.draft[selected].c).arg(doc.draft[selected].raw);
        const qreal w=p.fontMetrics().horizontalAdvance(value)+22;
        // Prefer the empty side of the slope. Keep adjacent handles visible,
        // even at the upper and lower boundaries of the graph.
        QRectF tip;
        int best=N*2+1;
        for(auto offset:{QPointF(-w-12,-39),QPointF(12,13),QPointF(-w-12,13),QPointF(12,-39),
                         QPointF(-w/2,-70),QPointF(-w/2,44)}){
            QRectF candidate(std::clamp(dot.x()+offset.x(),r.left(),r.right()-w),
                             std::clamp(dot.y()+offset.y(),r.top(),r.bottom()-26),w,26);
            auto margin=candidate.adjusted(-10,-10,10,10);
            int overlap=0;
            for(auto& series:{doc.draft,original})for(auto pt:series)overlap+=margin.contains(at(pt));
            if(overlap<best){best=overlap;tip=candidate;}
            if(!best)break;
        }
        p.setBrush(teal);p.drawRoundedRect(tip,6,6);
        p.setPen(boxColor);p.drawText(tip,Qt::AlignCenter,value);
    }
};

class Numbers final:public QStyledItemDelegate {
    const Document& doc;
public:
    Numbers(QObject* parent,const Document& d):QStyledItemDelegate(parent),doc(d){}
    QWidget* createEditor(QWidget* parent,const QStyleOptionViewItem&,const QModelIndex& idx)const override{
        if(!doc.loaded || (idx.column()!=1 && idx.column()!=2))return nullptr;
        if(idx.row()<0||idx.row()>=doc.rows())return nullptr;
        auto [lo,hi]=doc.limits(idx.row());
        QSpinBox *s=new QSpinBox(parent);
        if(idx.column()==1)s->setRange(lo.c,hi.c);else s->setRange(lo.raw,hi.raw);
        s->setFrame(false);s->setAlignment(Qt::AlignCenter);return s;
    }
};
} // namespace curves
