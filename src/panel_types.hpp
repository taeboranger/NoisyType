#pragma once
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDockWidget>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QPainter>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QSignalBlocker>
#include <QSlider>
#include <QTimer>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <memory>
#include <vector>

// Single audio producer. GUI consumes peak holds at its own rate.
// No sound buffers, locks, allocation or calls to Qt on the audio thread.
struct Monitor {
    std::atomic<float> above{0},below{0},strike{0},mix{0},ratio{0};
    std::atomic<int> ms{0};
    std::atomic<ULONGLONG> last{0},watchUntil{0};
    static void peak(std::atomic<float> &v,float value) {
        auto old=v.load(std::memory_order_relaxed);
        while(value>old && !v.compare_exchange_weak(old,value,std::memory_order_relaxed)) {}
    }
    void input(const float *l,const float *r,uint32_t frames) {
        auto now=GetTickCount64();
        last=now;
        if(now>=watchUntil) return;
        float hi=0,lo=0;
        for(uint32_t i=0;i<frames;++i) {
            hi=std::max(hi,l[i]); lo=std::min(lo,l[i]);
            if(r) { hi=std::max(hi,r[i]); lo=std::min(lo,r[i]); }
        }
        peak(above,hi); peak(below,-lo);
    }
    void publish(const nt::Engine &engine) {
        peak(strike,engine.detectedPeak); peak(mix,engine.addedPeak);
        ratio=engine.levelRatio(); ms=engine.capturedMs();
    }
    void flush() { above=0; below=0; strike=0; mix=0; }
};

class Scope final : public QWidget {
    struct Tick {float hi,lo;};
    std::array<Tick,80> history{};
    unsigned head=0;
    float level[2]={-72,-72};
    static float db(float v) {return std::clamp(20.f*std::log10(std::max(v,.00001f)),-72.f,0.f);}
public:
    Scope() {
        setFixedHeight(148);
        setToolTip("위는 마이크 원음의 4초 피크 파형입니다.\n타건 추정은 감지된 충격의 피크로, 목소리도 섞일 수 있습니다.\n추가음은 출력 제한을 거친 신호입니다. 두 미터는 dBFS 기준입니다.");
    }
    void clear() {history={}; level[0]=level[1]=-72; update();}
    void sample(Monitor *m) {
        history[head++%history.size()]=m ? Tick{m->above.exchange(0),m->below.exchange(0)} : Tick{};
        level[0]=std::max(level[0]-1.8f,m?db(m->strike.exchange(0)):-72.f);
        level[1]=std::max(level[1]-1.8f,m?db(m->mix.exchange(0)):-72.f);
        update();
    }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QColor teal("#60e3c1"), lilac("#b3a0ff"), faint("#95a7bd");
        p.setPen(Qt::NoPen); p.setBrush(QColor("#10151f"));
        p.drawRoundedRect(rect(),10,10);
        auto label=[&](int x,int y,int w,int align,QString s,QColor color) {
            p.setPen(color);
            p.drawText(QRect(x,y,w,19),align|Qt::AlignVCenter,s);
        };
        const int w=width()-28;
        label(14,7,w,Qt::AlignLeft,"마이크 원음",faint);
        label(14,7,w,Qt::AlignRight,"최근 4초",faint);
        p.setPen(QColor("#293342"));
        for(int i=0;i<=4;i++) p.drawLine(14+w*i/4,32,14+w*i/4,84);
        p.drawLine(14,58,14+w,58);
        const qreal pitch=w/qreal(history.size());
        p.setPen(QPen(teal,std::max(1.,pitch*.55),Qt::SolidLine,Qt::RoundCap));
        for(unsigned i=0;i<history.size();i++){
            auto t=history[(head+i)%history.size()];
            auto height=[](float v){return 26.*std::min(1.,std::sqrt(v*3.));};
            auto x=14+(i+.5)*pitch;
            if(t.hi+t.lo>.0001f) p.drawLine(QLineF(x,58-height(t.hi),x,58+height(t.lo)));
        }
        for(int i=0;i<2;i++) {
            int y=93+i*24;
            QColor tint=i ? lilac : teal;
            label(14,y,68,Qt::AlignLeft,i?"추가음":"타건 추정",tint);
            QString value=level[i]<=-72 ? "—" : QString::number(qRound(level[i]))+" dB";
            label(14,y,w,Qt::AlignRight,value,QColor("#e7eef8"));
            p.setPen(Qt::NoPen);
            QRectF track(84,y+7,w-132,6);
            p.setBrush(QColor("#2b3546")); p.drawRoundedRect(track,3,3);
            track.setWidth(track.width()*(level[i]+72)/72.);
            p.setBrush(tint); p.drawRoundedRect(track,3,3);
        }
    }
};

// OBS owns the parent and filter. A UI refresh takes only temporary strong refs.
using Weak=std::shared_ptr<obs_weak_source_t>;
using Source=std::unique_ptr<obs_source_t,decltype(&obs_source_release)>;
struct Target {
    QString name;
    Weak mic,filter;
    static Weak weak(obs_source_t *s) {return Weak(obs_source_get_weak_source(s),obs_weak_source_release);}
    Source lock() const {return Source(obs_weak_source_get_source(filter.get()),obs_source_release);}
    static void collect(obs_source_t *src,obs_source_t *f,void *context) {
        auto id=obs_source_get_id(f);
        if(!id || std::string_view(id)!="noisytyping_filter" || !obs_obj_get_data(f)) return;
        QString name=QString::fromUtf8(obs_source_get_name(src));
        QString label=QString::fromUtf8(obs_source_get_name(f));
        if(!label.isEmpty() && !label.startsWith("NoisyTyping ·")) name+="  /  "+label;
        static_cast<std::vector<Target>*>(context)->push_back({name,weak(src),weak(f)});
    }
    static bool scan(void *context,obs_source_t *s) {
        // Avoid holding the global sources lock while taking individual filter locks.
        static_cast<std::vector<Source>*>(context)->emplace_back(obs_source_get_ref(s),obs_source_release);
        return true;
    }
};
