#include "../src/engine.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>

#define CHECK(x) do { if(!(x)) {std::fprintf(stderr,"rate test failed at %d, %d Hz: %s\n",__LINE__,hz,#x); return 1;} } while(0)

namespace {
// A decaying tone lets us check pitch across rates without any real recordings.
float tap(int frame,int hz) {
    double t=double(frame)/hz;
    return t<.018 ? float(.12*std::sin(6.283185307*2600*t)*std::exp(-t/.0028)) : 0.f;
}
int run(int hz,nt::Engine::Calibration &bank) {
    auto engine=std::make_unique<nt::Engine>(123);
    auto &e=*engine;
    nt::Settings settings;
    settings.mode=nt::typing;
    std::vector<float> l(10007),r(l),dry(l),added(l),right(l);
    int sizes[]={1,3,71,257,512,1024,10007};
    int pos=0,block=0;
    while(pos<10*hz) {
        int n=std::min(sizes[block++%7],10*hz-pos);
        for(int i=0;i<n;i++) {
            int j=pos+i;
            l[i]=dry[i]=j<2*hz ? tap(j%(hz/10),hz) : 0.f;
            r[i]=l[i]*.5f;
        }
        e.process(l.data(),r.data(),n,settings,nullptr,nullptr,hz);
        pos+=n;
        CHECK(std::equal(l.begin(),l.begin()+n,dry.begin()));
        for(int i=0;i<n;i++) CHECK(r[i]==dry[i]*.5f);
        CHECK(e.capturing()==(pos<10*hz));
        CHECK(std::abs(e.capturedMs()-pos*1000/hz)<=1);
    }
    CHECK(e.capturedMs()==10000 && e.clipCount()>=14 && e.stats.mixed==0);
    auto local=std::make_unique<nt::Engine::Calibration>();
    e.snapshot(*local);
    CHECK(local->valid());
    if(!bank.count) bank=*local; // first capture is at 44.1 kHz
    e.restore(bank);
    CHECK(e.clipCount()==bank.count);
    settings.mode=nt::live;
    settings.density=0;
    const int n=hz/25;
    for(int i=0;i<n;++i) {
        l[i]=dry[i]=tap(i,hz);
        r[i]=l[i]*.5f;
    }
    e.process(l.data(),r.data(),n,settings,added.data(),right.data(),hz);
    CHECK(e.stats.plays==1 && e.stats.mixed>hz/100);
    CHECK(std::abs(e.stats.mixedSeconds-double(e.stats.mixed)/hz)<1.e-9);
    int crossings=0;
    for(int i=0;i<n;i++) {
        CHECK(l[i]==dry[i]+added[i] && r[i]==.5f*dry[i]+right[i]);
        CHECK(std::abs(right[i]-.5f*added[i])<.00001f);
        CHECK(std::abs(l[i])<=.97f && std::abs(r[i])<=.97f);
        if(i>hz/200 && i<=hz/80 && added[i-1]<0 && added[i]>=0) ++crossings;
    }
    CHECK(crossings>=17 && crossings<=22);
    // Change formats while a mask is pending. Never leak its tail.
    std::fill(l.begin(),l.end(),0.f);
    e.process(l.data(),nullptr,n,settings,nullptr,nullptr,hz==48000?44100:48000);
    CHECK(e.addedPeak==0 && e.clipCount()==bank.count);
    for(auto mode:{nt::live,nt::bypass}) {
        settings.mode=mode;
        std::fill(l.begin(),l.end(),.03125f);
        e.process(l.data(),nullptr,n,settings,nullptr,nullptr,hz);
        CHECK(std::all_of(l.begin(),l.end(),[](float v){return v==.03125f;}));
    }
    // A loud dry channel must survive intact. Limit only the new audio.
    e.restore(*local);
    settings.mode=nt::live;
    for(int i=0;i<n;++i) l[i]=tap(i,hz);
    e.process(l.data(),nullptr,n/3,settings,nullptr,nullptr,hz);
    CHECK(e.stats.plays==2);
    const auto limited=e.stats.limited;
    std::fill(l.begin(),l.end(),.99f);
    e.process(l.data(),nullptr,n,settings,nullptr,nullptr,hz);
    CHECK(e.stats.limited>limited);
    CHECK(std::all_of(l.begin(),l.end(),[](float v){return v==.99f;}));
    std::printf("%d Hz PASS: %d clips, %d crossings, %.3f s mixed\n",
                hz,local->count,crossings,e.stats.mixedSeconds);
    return 0;
}
}
int main() {
    auto bank=std::make_unique<nt::Engine::Calibration>();
    for(int hz:{44100,48000,8000,16000,22050,32000,44117,88200,96000,176400,192000})
        if(run(hz,*bank)) return 1;
    for(int hz:{0,7999,192001}) {
        auto e=std::make_unique<nt::Engine>(1);
        float x=.3f,added=1;
        e->process(&x,nullptr,1,{},&added,nullptr,hz);
        CHECK(x==.3f && added==0);
    }
}
