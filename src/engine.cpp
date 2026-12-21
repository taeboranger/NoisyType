#include "engine.hpp"
#include <algorithm>
#include <cmath>
#include <cstddef>
namespace nt {
using std::max;
using std::min;
void Profile::add(float c, float b, float p) {
    ++n;
    color += (c-color)/n;
    body += (b-body)/n;
    level += (p-level)/n;
}
void Engine::Features::merge(const Features &f) {
    total += f.total;
    mid += f.mid;
    high += f.high;
    detail += f.detail;
    peak = max(peak, f.peak);
}
static float draw(uint32_t &state) {
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return (state >> 8) * (1.f / 16777216.f);
}
// Weight fast changes as well as overall slope. Measure the incoming strike
// and its replacement layers on the same scale, independent of mic gain.
static float detailPower(float diff,float previousDiff) {
    float bend=diff-previousDiff;
    return diff*diff+1.5f*bend*bend;
}
float Engine::random() { return draw(state); }
void Engine::clearPending() {
    analysis={};
    mask={};
    inputRate=remainder=0;
    fake.fill({});
    mic.fill({});
    remaining=writePos=0;
    now = attack = {};
    phase = leftMs = refractory = 0;
    band[0] = band[1] = {};
    floor = base = .00008f;
    recentPeak=recentTone=0;
    ageMs=0;
    levels={};
}
void Engine::clearCalibration() {
    eraseClips();
    for (auto &p : profile) p = {};
    stats = {};
    clearPending();
}
void Engine::eraseClips() {
    for(int i=0;i<used;i++) clips[i].samples.fill({});
    used=available=elapsed=0;
    last=-1;
}
void Engine::restartTyping() {
    clearPending();
    eraseClips();
    mode=typing;
    profile[typing]={};
}
size_t Engine::Calibration::bytes() const {
    return offsetof(Calibration,clips)+sizeof(Clip)*count;
}
bool Engine::Calibration::valid() const {
    if(format!=version || count<minimumClips || count>capacity ||
       baseline.n<count || baseline.n>1000 || !(baseline.color>=0 && baseline.color<100) ||
       !(baseline.body>=0 && baseline.body<100) || !(baseline.level>0 && baseline.level<100)) return false;
    for(int i=0;i<count;++i) {
        const auto &c=clips[i];
        if(!(c.peak>=.002f && c.peak<.995f) || !(c.body>=0 && c.body<=1) ||
           !(c.tail>=0 && c.tail<=1) || !(c.brightness>=0 && c.brightness<100)) return false;
        for(auto &frame:c.samples)
            for(float v:frame) if(!(std::abs(v)<1)) return false;
    }
    return true;
}
void Engine::snapshot(Calibration &out) const {
    out.format=Calibration::version;
    out.count=used;
    out.baseline=profile[typing];
    std::copy_n(clips.begin(),used,out.clips.begin());
}
void Engine::restore(const Calibration &saved) {
    clearPending();
    eraseClips();
    mode=bypass;
    used=saved.count;
    profile[typing]=saved.baseline;
    std::copy_n(saved.clips.begin(),used,clips.begin());
}
void Engine::collect() {
    // 2 ms of pre-roll and 38 ms after the onset. Only keep isolated,
    // decaying impulses. Do not retain the surrounding recording.
    auto at=[&](int i) -> const Stereo& {return mic[(writePos+i)%length];};
    float peak=0, attackEnergy=0, before=0, late=0, tailPeak=0;
    float bodyPower=0, tailPower=0, edgePower=0, channelPower=0;
    for(int i=0;i<length;i++) {
        const auto &p=at(i);
        float v=max(std::abs(p[0]),std::abs(p[1]));
        if(!std::isfinite(p[0]) || !std::isfinite(p[1]) || v>=.995f) return;
        if(i<pre-24) before+=v*v;
        if(i>=pre && i<pre+288) {
            peak=max(peak,v);
            attackEnergy+=v*v;
            for(int c=0;c<2;c++) {
                float diff=p[c]-at(i-1)[c];
                edgePower+=detailPower(diff,at(i-1)[c]-at(i-2)[c]);
                channelPower+=p[c]*p[c];
            }
        }
        if(i>=336 && i<960) bodyPower+=v*v;
        if(i>=960 && i<1680) tailPower+=v*v;
        if(i>=length-480) {
            late+=v*v;
            tailPeak=max(tailPeak,v);
        }
    }
    if(peak<.002f || attackEnergy<.00006f || before*12>attackEnergy ||
       late>.55f*attackEnergy || tailPeak>.65f*peak) return;
    Clip &clip=clips[used++];
    clip.peak=peak;
    clip.body=std::sqrt(bodyPower/624);
    clip.tail=std::sqrt(tailPower/720);
    clip.brightness=std::sqrt(edgePower/channelPower);
    for(int i=0;i<length;i++) {
        // A short fade at the cut points only, preserving the original pitch and timing.
        float f=min(1.f,min(i/60.f,(length-1-i)/240.f));
        f=f*f*(3-2*f);
        for(int c=0;c<2;c++) clip.samples[i][c]=at(i)[c]*f;
    }
    if(used==capacity) mic.fill({});
}
// Draw a new section from another take. Prefer a similar decay and colour,
// but keep a separate random stream so the detector and hit schedule don't change.
int Engine::donor(int reference,int exclude,bool useTail) {
    const auto &a=clips[reference];
    const float relative=(useTail?a.tail:a.body)/a.peak;
    float best=1.e9f;
    int choice=-1;
    for(int i=0;i<used;i++) {
        if(i==reference || i==exclude) continue;
        const auto &b=clips[i];
        float value=(useTail?b.tail:b.body)/b.peak;
        float distance=std::abs(relative-value)/(.005f+relative+value);
        float score=distance+.4f*std::abs(a.brightness-b.brightness)+draw(partsState);
        if(score<best) { best=score; choice=i; }
    }
    return choice;
}

static float fade(int pos,int span) {
    float t=std::clamp(float(pos)/span,0.f,1.f);
    return t*t*(3.f-2.f*t);
}
void Engine::StrikeLevels::tick(const Features &f,bool eligible) {
    window[next]=eligible ? Power{f.total,f.mid} : Power{};
    next=(next+1)%6;
    float total=0,mid=0;
    for(const auto &w:window) {total+=w.total; mid+=w.mid;}
    quietest=min(quietest,mid);
    // Broad, short impacts only. Neither a continuous tone nor a single
    // loud outlier should set the gain for later, quieter keys.
    if(eligible && mid>.56f*total && total>loudest) loudest=total;
    if(++elapsed==40) {
        recent[slot]=loudest>6.f*quietest && loudest>288.f*.0009f*.0009f ?
            std::sqrt(loudest/288.f) : 0.f;
        slot=(slot+1)%16;
        elapsed=0;
        loudest=0;
        quietest=1;
    }
}
float Engine::StrikeLevels::match(float current) const {
    std::array<float,16> active{};
    int n=0;
    for(int i=0;i<16;++i) {
        float v=recent[(slot+15-i)%16];
        if(v>0) active[n++]=v;
    }
    if(n<3) return current;
    // Respond faster to a level drop than to an isolated soft key release.
    const float latest=max(active[0],active[1]);
    std::sort(active.begin(),active.begin()+n);
    // Prefer the louder part of the distribution over key releases.
    // Never let the largest observation alone set the reference.
    const float typical=min(active[min(n-2,(2*n)/3)],latest*1.3f);
    // Keep the dynamics of the detected strike, but compensate if its
    // initial few milliseconds were much softer than recent strikes.
    return std::clamp(.18f*current+.82f*typical,current*.82f,current*3.6f);
}

void Engine::play(int offset,float target,float tone,float strikeRms) {
    if(used<minimumClips || target<=0) return;
    if(!available) {
        for(int i=0;i<used;i++) bag[i]=i;
        for(int i=used-1;i>0;i--) std::swap(bag[i],bag[int(random()*(i+1))]);
        if(bag[used-1]==last) std::swap(bag[0],bag[used-1]);
        available=used;
    }
    // Pick within a shuffled subset without replacing any used attack.
    if(tone>0 && available>1) {
        float best=1.e9f;
        int choice=available-1;
        for(int i=available-1;i>=max(0,available-8);--i) {
            if(bag[i]==last) continue;
            const Clip &clip=clips[bag[i]];
            float weak=max(0.f,1.f-clip.peak*1.6f/target);
            float score=weak+.85f*std::abs(tone-clip.brightness)+.32f*draw(partsState);
            if(score<best) {best=score; choice=i;}
        }
        std::swap(bag[choice],bag[available-1]);
    }
    last=bag[--available];
    const int middle=donor(last,-1,false);
    const int end=donor(last,middle,true);
    const auto &a=clips[last], &b=clips[middle], &c=clips[end];
    const int split1=312+int(draw(partsState)*96);
    const int split2=816+int(draw(partsState)*192);
    // Preserve the first clip's decay envelope. Avoid raising a quiet donor's
    // room noise or allowing a second impact to dominate the first one.
    auto sectionScale=[&](float source,float wanted,float peak) {
        return min(1.8f,min(1.25f*a.peak/peak,(wanted+.003f*a.peak)/(source+.003f*peak)));
    };
    const float bodyScale=sectionScale(b.body,a.body,b.peak);
    const float tailScale=sectionScale(c.tail,a.tail,c.peak);
    // A fourth take contributes to the initial impact, before the splice.
    // Keep its onset within half a millisecond and cap the gain of quiet takes.
    int accent=int(draw(partsState)*used);
    while(accent==last || accent==middle || accent==end) accent=(accent+1)%used;
    const auto &other=clips[accent];
    const float blend=tone>0 ? .30f+.19f*draw(partsState) : 0.f;
    const float accentScale=blend*min(2.f,a.peak/other.peak);
    const int shift=int(draw(partsState)*49)-24;
    std::array<Stereo,length> key;
    // A neutral test impulse isolates the splice stage. Live events also
    // vary the playback rate slightly and tilt the added signal's spectrum.
    const float speed=tone>0 ? .966f+.068f*draw(partsState) : 1.f;
    float power=0, edges=0;
    for(int i=0;i<length;i++) {
        // Return to the original time grid before the end fade.
        const float pos=i+(speed-1.f)*i*(1.f-i/float(length-1));
        const int j=min(int(pos),length-2);
        const float frac=pos-j;
        float u=fade(j-split1,120), v=fade(j-split2,240);
        for(int channel=0;channel<2;channel++) {
            auto sample=[&](const Clip &clip) {
                float x=clip.samples[j][channel];
                return x+frac*(clip.samples[j+1][channel]-x);
            };
            float start=0;
            if(u<1) {
                const int k=max(0,j+shift);
                float second=other.samples[k][channel];
                second+=frac*(other.samples[k+1][channel]-second);
                start=(1-blend)*sample(a)+accentScale*second*fade(i,48);
            }
            const float value=(1-u)*start+(u-v)*bodyScale*sample(b)+v*tailScale*sample(c);
            key[i][channel]=value;
            if(i>=pre && i<pre+288) {
                float diff=value-key[i-1][channel];
                power+=value*value;
                edges+=detailPower(diff,key[i-1][channel]-key[i-2][channel]);
            }
        }
    }
    // Match the actual splice after interpolation. A symmetric shelf only
    // reads the prepared clip, so it needs no future microphone samples.
    float measured=std::sqrt(edges/max(1.e-12f,power));
    const float tilt=tone>0 ? std::clamp(2.6f*(tone-measured)/
        max(.15f,measured)+.2f*(draw(partsState)-.5f),-.82f,2.2f) : 0.f;
    float peak=0;
    std::array<float,length/48> msEnergy{};
    for(int channel=0;channel<2;++channel) {
        float prev=0, prev2=0;
        for(int i=0;i<length;++i) {
            float value=key[i][channel];
            if(i>=2 && i<length-2) {
                float smooth=.375f*value+.25f*(prev+key[i+1][channel])+
                    .0625f*(prev2+key[i+2][channel]);
                key[i][channel]+=tilt*(value-smooth);
            }
            prev2=prev;
            prev=value;
            peak=max(peak,std::abs(key[i][channel]));
            msEnergy[i/48]+=key[i][channel]*key[i][channel];
        }
    }
    float gain=min(1.85f,target/max(.001f,peak));
    if(strikeRms>0) {
        // Use the loudest 6 ms of the final recombination. Both calibrated
        // channels are included (the mono path duplicates its sample).
        float energy=0,maximum=0;
        for(int i=0;i<length/48;++i) {
            energy+=msEnergy[i];
            if(i>=6) energy-=msEnergy[i-6];
            maximum=max(maximum,energy);
        }
        float actual=std::sqrt(maximum/(2.f*288));
        float wanted=strikeRms/max(.0005f,actual);
        gain=min(wanted,min(14.f,.22f/max(.001f,peak)));
    }
    ++stats.plays;
    for(int i=0;i<length;i++) {
        auto &dst=fake[(cursor+offset+i)%ring];
        dst[0]+=gain*key[i][0];
        dst[1]+=gain*key[i][1];
    }
}
void Engine::frame(int end, Settings s) {
    if(s.mode==live) levels.tick(now,!s.requireActivity || s.keyboard);
    if(ageMs>0 && --ageMs==0) recentPeak=recentTone=0;
    float level = std::sqrt(now.mid/48);
    float noise = max(.00008f, min(floor*2,base));
    float threshold = max(.00055f, max(noise*3.2f, base*1.85f)) / s.sensitivity;
    if (s.keyboard) threshold *= .90f;
    // Compare against a slow noise estimate and the recent signal separately.
    base += (level-base)*(level>base ? .18f : .065f);
    floor += (level-floor)*(level>floor ? .004f : .04f);
    if (refractory>0) --refractory;
    if (!leftMs && !refractory && level>threshold && now.peak>.0014f) {
        attack=tail={};
        attackFloor=noise;
        leftMs=10;
        hint=s.keyboard;
    }
    if (!leftMs) return;
    if(leftMs>4) attack.merge(now);
    else tail.merge(now);
    hint |= s.keyboard;
    --leftMs;
    // Decide early only with both local activity and a matching calibration.
    const bool fast = leftMs==7 && hint && s.mode==live && profile[typing].n>=3;
    if(leftMs && !fast) return;
    const float mid = std::sqrt(attack.mid/(fast ? 144.f : 288.f));
    const float body = std::sqrt(attack.mid/max(attack.total,1.e-18f));
    const float color = std::sqrt(attack.high/max(attack.mid,1.e-18f));
    const float crest = attack.peak/max(mid,.000001f);
    if (fast) {
        const auto &p=profile[typing];
        if (std::abs(color-p.color)+.8f*std::abs(body-p.body)>.18f ||
            body<.5f || color<.18f || color>.94f || crest<1.9f ||
            mid<max(.00065f,attackFloor*2.25f)) return;
        leftMs=0;
    }
    if (mid<max(.00039f,attackFloor*1.45f) || body<.23f || color<.15f || crest<1.75f) return;
    const float sustain = std::sqrt(tail.mid/192)/mid;
    if(sustain>1.25f || (sustain>.78f && crest<3.5f)) return;
    refractory=34;
    if (s.mode!=live) {
        if(s.mode==typing) {
            if(!capturing() || elapsed<rate/4) return;
            remaining=length-pre-480;
        }
        if (s.mode!=bypass) profile[s.mode].add(color,body,mid);
        return;
    }
    auto &keys=profile[typing];
    auto distance=[&](const Profile& p) {
        return std::abs(p.color-color)+.8f*std::abs(p.body-body);
    };
    bool match=keys.n>=3 && distance(keys)<.19f;
    bool other=false;
    for (auto m : {mouse,speech,room}) {
        const auto &p=profile[m];
        if(p.n>=3 && distance(p)<.125f && (!match || distance(p)+.035f<distance(keys))) other=true;
    }
    if(s.requireActivity && !hint) return;
    // A hint relaxes evidence thresholds, never initiates synthesis on its own.
    if (!hint && other) return;
    if (!hint && !match && (body<.57f || color<.21f || color>.82f || crest>6.f || sustain>.68f)) return;
    if (hint && (body<.43f || color>1.12f || sustain>.88f)) return;
    ++stats.hits;
    detectedPeak=max(detectedPeak,attack.peak);
    if (hint) ++stats.hints;
    if (s.strength<=0 || used<minimumClips) return;
    int onset=end-(fast ? 144 : 480);
    if (onset<0) ++stats.early;
    // Update from short, distinct attacks only. Never sample the live stream.
    // A single loud outlier cannot set the level for the following events.
    const float edge=std::sqrt(attack.detail/max(attack.total,1.e-18f));
    const bool clean=!other && body>.62f && sustain<.68f && crest>1.95f &&
        mid>max(.0007f,attackFloor*2.6f);
    const float anchor=max(.002f,keys.level*4.f);
    if(clean) {
        if(!ageMs) {
            recentPeak=anchor;
            recentTone=std::clamp(edge,.12f,1.2f);
        }
        const float observed=std::clamp(attack.peak,recentPeak*.25f,recentPeak*2.5f);
        recentPeak+=(observed-recentPeak)*(observed<recentPeak ? .43f : .25f);
        recentTone+=.32f*std::clamp(edge-recentTone,-.36f,.36f);
        ageMs=1600;
        ++stats.updates;
    }
    float levelCap=ageMs ? recentPeak*2.4f : anchor*1.75f;
    if(!clean) levelCap=min(levelCap,anchor*1.75f);
    const float target=min(.22f,min(attack.peak,levelCap))*s.strength;
    const float tone=std::clamp(clean ? .6f*recentTone+.4f*edge :
        (ageMs ? recentTone : keys.color*keys.body),.09f,1.6f);
    float current=std::sqrt(attack.total/(fast ? 144.f : 288.f));
    // Leave ambiguous, sustained sounds on the conservative V5 peak rule.
    const float strike=clean ? min(.055f,levels.match(current))*s.strength : 0.f;
    const float first=.85f+.15f*random();
    play(max(0,onset-pre+int(random()*72)-36),target*first,tone,strike*(first+.08f));
    // The user controls the ceiling. Back off in noise and sustained speech.
    const float chance=std::clamp(s.density,0.f,1.f)*(clean ? 1.f : .45f);
    if(random()<chance) {
        int delay=1056+int(1872*random());
        const float second=.55f+.28f*random();
        play(end+delay,target*second,tone,strike*(second+.26f));
        ++stats.doubles;
    }
}
namespace {
// Blackman-windowed sinc, built once at module load. Widen the input
// support before decimation so ultrasonic content cannot alias into clicks.
constexpr int lobes=12, resolution=1024;
const auto kernel=[] {
    std::array<float,lobes*resolution+1> table{};
    table[0]=1;
    for(int i=1;i<lobes*resolution;++i) {
        double x=3.141592653589793*i/resolution;
        table[i]=float(std::sin(x)/x*(.42+.5*std::cos(x/lobes)+.08*std::cos(2*x/lobes)));
    }
    return table;
}();
}
void Engine::Converter::configure(int from,int to) {
    scale=std::min(1.f,float(to)/from);
    radius=(lobes*max(from,to)+to-1)/to;
    static_assert(2*lobes*6<=160); // worst ratio is 48 kHz to 8 kHz
}
void Engine::Converter::push(Stereo v) {
    if(!pos) pos=int(history.size());
    history[--pos]=v;
}
Engine::Stereo Engine::Converter::read(float lag) const {
    Stereo result{};
    float sum=0;
    int k=pos;
    for(int i=0;i<2*radius;++i) {
        float distance=std::abs((i+1-radius)-lag)*scale;
        if(distance<lobes) {
            float w=kernel[int(distance*resolution+.5f)];
            sum+=w;
            for(int c=0;c<2;++c) result[c]+=history[k][c]*w;
        }
        if(++k==int(history.size())) k=0;
    }
    return {result[0]/sum,result[1]/sum};
}

void Engine::analyze(Stereo input,int end,Settings s) {
    if(capturing()) {
        mic[writePos]=input;
        writePos=(writePos+1)%length;
        if(remaining && --remaining==0) collect();
        if(++elapsed==captureLimit) {
            mic.fill({});
            remaining=0;
        }
    }
    for(int c=0;c<(stereo?2:1);++c) {
        auto &f=band[c];
        float v=input[c];
        if(!std::isfinite(v)) v=0;
        float d=v-f.prev;
        f.prev=v;
        f.slow+=.105f*(v-f.slow);
        float high=v-f.slow;
        float scale=stereo?.5f:1.f;
        now.total+=scale*v*v;
        now.mid+=scale*high*high;
        now.high+=scale*d*d;
        now.detail+=scale*detailPower(d,f.prevDiff);
        f.prevDiff=d;
        now.peak=max(now.peak,std::abs(high));
    }
    if(++phase==48) {
        frame(end,s);
        now={};
        phase=0;
    }
}

void Engine::process(float *l,float *r,int n,Settings s,float *added,float *addedRight,int hz) {
    detectedPeak=addedPeak=0;
    if(!supportedRate(hz)) s.mode=bypass;
    if (s.mode!=mode) {
        clearPending();
        mode=s.mode;
        if(mode==typing) eraseClips();
        if (mode!=live && mode!=bypass) profile[mode]={};
    }
    if (mode==bypass || (mode==live && s.strength<=0)) {
        clearPending();
        if(added) std::fill_n(added,n,0.f);
        if(addedRight) std::fill_n(addedRight,n,0.f);
        return;
    }
    if(inputRate!=hz || stereo!=(r!=nullptr)) {
        clearPending();
        inputRate=hz;
        stereo=r!=nullptr;
        analysis.configure(hz,rate);
        mask.configure(rate,hz);
    }
    const auto before=stats.mixed;
    const bool native=hz==rate;
    // Bound the number of detector ticks per block, including fractional carry.
    const int block=2048*hz/rate;
    while(n>0) {
        int count=min(block,n);
        int ticks=0;
        int clock=remainder;
        for(int i=0;i<count;i++) {
            Stereo x{l[i],r?r[i]:l[i]};
            if(native) {
                analyze(x,i+1,s);
                continue;
            }
            for(float &v:x) if(!std::isfinite(v)) v=0;
            analysis.push(x);
            clock+=rate;
            while(clock>=hz) {
                clock-=hz;
                analyze(analysis.read(float(clock)/rate),++ticks,s);
            }
        }
        // Replay exactly the same rational clock. Only pull synthesized audio
        // from the ring, never resample or delay the original microphone.
        auto pop=[&] {
            Stereo value=fake[cursor];
            fake[cursor]={};
            cursor=(cursor+1)%ring;
            return value;
        };
        for(int i=0;i<count;++i) {
            Stereo a;
            if(native) a=pop();
            else {
                remainder+=rate;
                while(remainder>=hz) {
                    remainder-=hz;
                    mask.push(pop());
                }
                // Unlike the input tick, this output instant lies *after*
                // the last tick. Use one extra tick of causal support.
                a=mask.read(1.f-float(remainder)/hz);
            }
            float magnitude=max(std::abs(a[0]),std::abs(a[1]));
            if(magnitude>0) {
                float peak=max(std::abs(l[i]),r?std::abs(r[i]):0.f);
                float roomLeft=max(0.f,.97f-peak);
                if(magnitude>roomLeft) {
                    ++stats.limited;
                    float scale=roomLeft/magnitude;
                    a[0]*=scale;
                    a[1]*=scale;
                }
                if(a[0]!=0 || (r && a[1]!=0)) {
                    addedPeak=max(addedPeak,max(std::abs(a[0]),r?std::abs(a[1]):0.f));
                    l[i]+=a[0];
                    if(r) r[i]+=a[1];
                    ++stats.mixed;
                }
            }
            if(added) added[i]=a[0];
            if(addedRight) addedRight[i]=a[1];
        }
        l+=count;
        if(r) r+=count;
        if(added) added+=count;
        if(addedRight) addedRight+=count;
        n-=count;
    }
    stats.mixedSeconds+=double(stats.mixed-before)/hz;
}
}
