#include <obs-module.h>
#include "engine.hpp"
#include "host.hpp"
#include "activity.hpp"
#include <atomic>
#include <cstdio>
#include <new>
#include <algorithm>
#include <string_view>
#include <bcrypt.h>
#include "panel_types.hpp"
#include "sample_history.hpp"
#pragma comment(lib, "bcrypt.lib")
OBS_DECLARE_MODULE()
#ifdef NT_FREECSHOT
OBS_MODULE_AUTHOR("NoisyType")
MODULE_EXPORT const char *obs_module_name(void) {return "NoisyType for FreecShot Plus";}
MODULE_EXPORT const char *obs_module_description(void) {return "마이크 원음에 보정된 타건음을 더하는 오디오 필터";}
#else
MODULE_EXPORT const char *obs_module_description(void) {return "NoisyTyping · additive typing mask prototype";}
#endif
namespace {
uint32_t seed() {
    uint32_t v=0;
    if(BCryptGenRandom(nullptr,reinterpret_cast<PUCHAR>(&v),sizeof(v),BCRYPT_USE_SYSTEM_PREFERRED_RNG))
        v=GetTickCount();
    return v;
}
enum class InputState { waiting, usable, unsupported };
struct Filter {
    Monitor monitor;
    // OBS may rebuild a property sheet when the dock changes a setting.
    // Keep these choices per filter, for this session only.
    std::atomic<bool> expanded{false}, statisticsOpen{false}, helpOpen{false};
    nt::Engine engine{seed()};
    SampleHistory previous;
    std::atomic<bool> recall{false}, restored{false};
    bool collecting=false; // owned by the audio callback
    nt::Activity activity;
    std::atomic<int> mode{nt::live}, strength{65}, sensitivity{100};
    std::atomic<bool> useHint{false}, reset{false};
    std::atomic<InputState> input{InputState::waiting};
    std::atomic<bool> restart{false}, capturing{false}, resetStats{false};
    std::atomic<int> plays{0}, updates{0}, doubles{0}, density{60};
    std::atomic<int> hits{0}, keys{0}, mouse{0}, talk{0}, speech{0}, hints{0}, clips{0};
    std::atomic<int> sampleRate{0};
    std::atomic<double> mixedSeconds{0};
    std::atomic<int64_t> limited{0};
    uint64_t lastEnd=0;
    explicit Filter(obs_source_t *source) : previous(obs_source_get_uuid(source)) {
        if(previous.restore(engine)) {
            mode=nt::bypass;
            restored=true;
            clips=engine.clipCount();
            keys=engine.profile[nt::typing].n;
        }
    }
    void forget() {
        mode=nt::bypass;
        recall=false;
        restart=false;
        restored=false;
        reset=true;
        clips=0;
        previous.erase();
    }
    void loadPrevious() {
        if(!previous.count() || capturing) return;
        mode=nt::bypass;
        restored=true;
        recall=true;
    }
};
void update(void *data,obs_data_t *settings) {
    auto &f=*static_cast<Filter*>(data);
    f.strength=std::clamp(int(obs_data_get_int(settings,"strength")),0,100);
    f.density=std::clamp(int(obs_data_get_int(settings,"density")),0,100);
    f.sensitivity=std::clamp(int(obs_data_get_int(settings,"sense")),50,160);
    f.useHint=obs_data_get_bool(settings,"hint");
}
obs_audio_data *process(void *data,obs_audio_data *a) {
    auto &f=*static_cast<Filter*>(data);
    auto *audio=obs_get_audio();
    auto channels=audio ? audio_output_get_channels(audio) : 0;
    const int hz=audio ? int(audio_output_get_sample_rate(audio)) : 0;
    f.sampleRate=hz;
    if (!nt::supportedRate(hz) || channels<1 || channels>2 ||
        !a->data[0] || (channels==2 && !a->data[1])) {
        f.input=InputState::unsupported;
        f.engine.clearPending();
        return a;
    }
    f.input=InputState::usable;
    if (f.reset.exchange(false)) {
        f.collecting=false;
        f.engine.clearCalibration();
    }
    if(f.recall.exchange(false)) {
        f.collecting=false;
        f.restored=f.previous.restore(f.engine);
    }
    if (f.resetStats.exchange(false)) f.engine.stats={};
    if(f.lastEnd && (a->timestamp>f.lastEnd+100000000 || a->timestamp+100000000<f.lastEnd))
        f.engine.clearPending();
    f.lastEnd=a->timestamp+uint64_t(a->frames)*1000000000/hz;
    // One option now selects the old hint + require combination. Ignore legacy
    // "require" values, including false in previously saved OBS scenes.
    const bool connected=f.useHint && f.activity.connected();
    nt::Settings s{nt::Mode(f.mode.load()), f.strength*.01f,f.sensitivity*.01f,
                   connected && f.activity.recent(),connected,f.density*.01f};
    if(s.mode==nt::typing && f.restart.exchange(false)) {
        f.engine.restartTyping();
        f.collecting=true;
    }
    if(f.collecting && s.mode!=nt::typing) {
        f.collecting=false;
        if(s.mode==nt::live && !f.reset) f.previous.capture(f.engine,f.reset);
        else {
            // Cancel a partial take without committing or reusing it.
            f.engine.restartTyping();
            f.restored=!f.reset && f.previous.restore(f.engine);
        }
    }
    auto *left=reinterpret_cast<float*>(a->data[0]);
    auto *right=channels==2?reinterpret_cast<float*>(a->data[1]):nullptr;
    f.monitor.input(left,right,a->frames);
    f.engine.process(left,right,int(a->frames),s,nullptr,nullptr,hz);
    if(f.collecting && !f.engine.capturing()) {
        f.collecting=false;
        if(!f.reset && f.mode!=nt::bypass) f.previous.capture(f.engine,f.reset);
    }
    f.monitor.publish(f.engine);
    auto &st=f.engine.stats;
    f.plays=st.plays;
    f.updates=st.updates; f.doubles=st.doubles;
    f.hits=st.hits; f.mixedSeconds=st.mixedSeconds; f.limited=st.limited; f.hints=st.hints;
    f.keys=f.engine.profile[nt::typing].n;
    f.clips=f.engine.clipCount();
    f.capturing=f.engine.capturing();
    f.mouse=f.engine.profile[nt::mouse].n;
    f.speech=f.engine.profile[nt::speech].n;
    f.talk=f.engine.profile[nt::talking].n;
    return a;
}
const char *labels[]={"Noisy Typing 켜짐","주변 소리 측정","목소리 측정","마우스 측정","타건 보정","말하며 타건 측정","Noisy Typing 꺼짐"};

void switchMode(Filter &f,int next) {
    if(next==nt::typing) {
        if(f.previous.busy()) return;
        f.restored=false;
        f.recall=false;
        f.clips=0;
        f.capturing=true;
        f.monitor.ms=0;
        f.restart=true;
    }
    f.mode=next;
}
constexpr const char *repeatLabel="가짜 타건음을 한 번 더 넣을 확률";
constexpr const char *repeatTip=
    "타건을 감지하면 가짜 소리를 한 번 넣고, 이 확률로 한 번 더 넣어요.\n"
    "0%여도 첫 소리는 나와요. 타건이 불분명하면 확률이 낮아져요.";
constexpr const char *sensitivityTip=
    "높이면 작은 타건음도 잘 잡지만, 말소리나 마우스 클릭도 타건으로 잘못 잡을 수 있어요.\n"
    "낮추면 이런 실수가 줄지만, 약하게 누른 키는 놓칠 수 있어요.";
constexpr const char *keyboardTip=
    "보조 앱이 연결되면 최근 키보드 입력과 타건음이 모두 있을 때만 소리를 더해요.\n"
    "KeyboardActivity.exe와 연결이 끊기면 마이크 소리만 사용해요.";
constexpr const char *quickHelp=
    "<b>무슨 일을 하나요?</b><br>"
    "목소리는 그대로 두고 가짜 키보드 소리를 섞어요.<br><br>"
    "<b>처음엔 어떻게 하나요?</b><br>"
    "‘보정 시작’을 누르고 10초간 말없이 타이핑한 뒤 ‘켜기’를 누르세요. 이때 녹음된 소리가 방송에 쓰여요.<br><br>"
    "<b>다음 방송에서도 쓸 수 있나요?</b><br>"
    "마지막 보정은 이 PC에 ‘이전 샘플’로 자동 저장돼요. 다음엔 ‘켜기’만 누르세요. 마이크를 옮겼다면 다시 보정하세요.<br><br>"
    "<b>추가음이 안 들려요</b><br>"
    "보정 후 추가음 크기를 올려 " NT_HOST_LABEL "로 녹화해 보세요.<br><br>"
    "<b>키보드 보조가 꼭 필요한가요?</b><br>"
    "꺼도 마이크만으로 작동해요. 켜면 보조 앱이 연결된 동안 키보드 입력도 있어야 소리를 더해요.<br><br>"
    "<b>비밀번호를 입력해도 되나요?</b><br>"
    "보장할 수 없어요. 먼저 마이크를 음소거하세요.";
#include "panel.inc"

void show(obs_properties_t *p,const char *name,bool visible) {
    obs_property_set_visible(obs_properties_get(p,name),visible);
}
bool shown(obs_properties_t *p,const char *name) {
    return obs_property_visible(obs_properties_get(p,name));
}
void title(obs_properties_t *p,const char *name,const char *text) {
    obs_property_set_description(obs_properties_get(p,name),text);
}

// Mode changes only affect which operations are available, not disclosure state.
void status(obs_properties_t *p,Filter *f,bool insufficient=false) {
    const int mode=f ? f->mode.load() : nt::live;
    const int clips=f ? f->clips.load() : 0;
    const bool ready=clips>=nt::Engine::minimumClips;
    const bool measuring=mode!=nt::live && mode!=nt::bypass;
    const bool typing=mode==nt::typing;
    const bool advanced=shown(p,"advanced");
    const bool details=shown(p,"details");
    const bool connected=f && f->useHint && f->activity.connected();
    const char *input=connected ? "키보드 입력과 타건음 모두 확인" :
        (f && f->useHint ? "보조 앱 미연결 · 마이크만 사용" : "마이크만 사용");
    const char *heading=labels[mode];
    const char *tip=nullptr;
    if(f && f->input==InputState::unsupported) {
        heading="지원하지 않는 입력";
        tip=NT_HOST_LABEL " 모노·스테레오 입력과 샘플 레이트(8~192 kHz)를 확인하세요.";
    } else if(typing) {
        if(insufficient || (f && !f->capturing && !ready)) {
            heading="샘플 부족";
            tip="샘플이 4개 이상 필요해요. 타건을 계속하거나 다시 시작하세요.";
        } else if(f && !f->capturing && ready) {
            heading="보정 완료";
            tip="‘켜기’를 누르면 방금 녹음한 소리를 사용해요.";
        } else {
            heading="타건 보정 중";
            tip="10초 동안 말없이 여러 키를 누른 뒤 ‘켜기’를 누르세요.";
        }
    } else if(measuring) {
        tip=mode==nt::talking ? "10초간 말하면서 타건한 뒤 측정을 마치세요." :
            "5초간 측정한 뒤 측정을 마치세요.";
    } else if(!ready) {
        heading=labels[nt::bypass];
        tip="10초간 말없이 타이핑하세요. 보정 샘플은 이 PC에 자동 저장돼요.";
    } else if(mode==nt::bypass && f && f->restored) {
        tip="이전 샘플을 불러왔어요. ‘켜기’를 누르면 사용해요.";
    } else if(mode==nt::bypass) {
        tip="추가음이 꺼져 있습니다. 보정 샘플은 유지됩니다.";
    }
    if(auto error=f?f->previous.error():nullptr) tip=error;
    char text[768];
    std::snprintf(text,sizeof(text),"<b>%s</b>  ·  샘플 %d개<br>%s",heading,clips,tip ? tip : input);
    title(p,"state",text);
    show(p,"m4",(!ready && !measuring) || (typing && !ready && (insufficient || !f->capturing)));
    obs_property_set_enabled(obs_properties_get(p,"m4"),!f || f->input!=InputState::unsupported);
    title(p,"m4",typing ? "보정 다시 시작" : "보정 시작  ·  10초");
    show(p,"m0",measuring || (ready && mode==nt::bypass));
    title(p,"m0",measuring && !typing ? "측정 마치기" : "켜기");
    show(p,"m6",(mode==nt::live && ready) || typing);
    title(p,"m6",typing ? "보정 중단" : "끄기");
    show(p,"density",advanced);
    show(p,"stats",advanced);
    obs_property_set_enabled(obs_properties_get(p,"recalibrate"),ready && !measuring);
    for(const char *key:{"m1","m2","m3","m5","erase"})
        obs_property_set_enabled(obs_properties_get(p,key),!measuring);
    title(p,"more",advanced ? "고급 설정 닫기" : "고급 설정 열기");
    title(p,"stats",details ? "통계 닫기" : "통계 보기");
    title(p,"help",shown(p,"answers") ? "도움말 닫기" : "도움말");
    if(!f) return;
    char rateLabel[40];
    std::snprintf(rateLabel,sizeof(rateLabel),"%.6g kHz",f->sampleRate.load()/1000.);
    std::snprintf(text,sizeof(text),
        "<b>감지 %d회</b>  ·  추가음 예약 %d회<br>"
        "키보드 보조 %d회  ·  두 번째 추가음 %d회<br>"
        "음량·음색 갱신 %d회  ·  혼합 %.2f초<br>"
        "출력 제한 %lld샘플  ·  샘플 %d / %d개<br><br>"
        "<b>보정 후보</b><br>목소리 %d  ·  클릭 %d  ·  타건 %d  ·  말하며 타건 %d<br>"
        "%s  ·  %s<br>NoisyTyping " NT_UI_VERSION "  ·  보호 효과 미검증",
        f->hits.load(),f->plays.load(),f->hints.load(),f->doubles.load(),f->updates.load(),
        f->mixedSeconds.load(),f->limited.load(),clips,nt::Engine::capacity,
        f->speech.load(),f->mouse.load(),f->keys.load(),f->talk.load(),
        f->input==InputState::usable ? rateLabel : "입력 대기 또는 미지원",input);
    title(p,"numbers",text);
}

bool click(obs_properties_t *p,obs_property_t *prop,void *data) {
    auto *f=static_cast<Filter*>(data);
    if(!f) return false;
    const std::string_view key=obs_property_name(prop);
    bool confirm=shown(p,"x");
    show(p,"x",false);
    show(p,"erase",true);
    if(key=="panel") {
        openPanel(f);
    } else if(key=="help") {
        show(p,"answers",!shown(p,"answers"));
    } else if(key=="more") {
        show(p,"advanced",!shown(p,"advanced"));
        show(p,"details",false);
    } else if(key=="stats" && shown(p,"advanced")) {
        show(p,"details",!shown(p,"details"));
    } else if(key=="erase") {
        show(p,"erase",false);
        show(p,"x",true);
    } else if(key=="x" && confirm) {
        f->forget();
    } else if(key=="zero") {
        f->resetStats=true;
        f->hits=0; f->plays=0; f->hints=0; f->mixedSeconds=0; f->limited=0;
        f->updates=0; f->doubles=0;
    } else if(key=="recalibrate" || (key.size()==2 && key[0]=='m')) {
        const int next=key=="recalibrate" ? nt::typing : key[1]-'0';
        if(next==nt::live && f->mode==nt::typing && f->clips<nt::Engine::minimumClips) {
            status(p,f,true);
            return true;
        }
        switchMode(*f,next);
    }
    f->expanded=shown(p,"advanced");
    f->statisticsOpen=shown(p,"details");
    f->helpOpen=shown(p,"answers");
    status(p,f);
    return true;
}
bool changed(obs_properties_t *p,obs_property_t *,obs_data_t *settings) {
    const bool visible=obs_data_get_int(settings,"strength")==0;
    if(shown(p,"muted")==visible) return false;
    show(p,"muted",visible);
    return true;
}
obs_properties_t *properties(void *data) {
    auto *p=obs_properties_create();
    auto *settings=obs_properties_create();
    auto *details=obs_properties_create();
    auto button=[&](obs_properties_t *group,const char *key,const char *text) {
        obs_properties_add_button2(group,key,text,click,data);
    };
    auto note=[](obs_properties_t *group,const char *key,const char *text) {
        auto *n=obs_properties_add_text(group,key,text,OBS_TEXT_INFO);
        obs_property_text_set_info_word_wrap(n,true);
        return n;
    };
    auto slider=[](obs_properties_t *group,const char *key,const char *name,int lo,int hi,int step) {
        auto *s=obs_properties_add_int_slider(group,key,name,lo,hi,step);
        obs_property_int_set_suffix(s,"%");
        return s;
    };
    if(panelAvailable()) button(p,"panel","NoisyTyping  ·  전용 패널 열기");
    note(p,"state","입력 대기");
    button(p,"m4","보정 시작");
    button(p,"m0","켜기");
    button(p,"m6","끄기");
    obs_property_set_modified_callback(slider(p,"strength","추가음 크기",0,100,1),changed);
    obs_property_text_set_info_type(note(p,"muted","크기가 0%라 원본만 출력됩니다."),OBS_TEXT_INFO_WARNING);
    show(p,"muted",false);
    obs_property_set_long_description(slider(settings,"density",repeatLabel,0,100,1),repeatTip);
    button(p,"more","고급 설정 열기");
    obs_property_set_long_description(slider(settings,"sense","감지 민감도",50,160,5),sensitivityTip);
    obs_property_set_long_description(obs_properties_add_bool(settings,"hint","키보드 보조"),keyboardTip);
    note(settings,"helper","보조 앱 연결 중에는 키보드 입력과 타건음이 모두 필요해요. 미연결 시 마이크만 사용해요.");
    button(settings,"recalibrate","타건 다시 보정  ·  기존 샘플 교체");
    note(settings,"optional","<b>선택 측정</b>  ·  측정 중에는 원본이 출력됩니다.");
    button(settings,"m1","주변 소리  ·  5초");
    button(settings,"m2","목소리  ·  5초");
    button(settings,"m3","마우스 클릭  ·  5초");
    button(settings,"m5","말하며 타건  ·  10초");
    button(settings,"erase","보정 데이터와 이전 샘플 삭제…");
    button(settings,"x","이 PC에 저장된 이전 샘플까지 삭제 확인");
    button(settings,"stats","통계 보기");
    obs_properties_add_group(p,"advanced","감지와 보정",OBS_GROUP_NORMAL,settings);
    note(details,"numbers","집계 대기");
    button(details,"refresh","상태 새로고침");
    button(details,"zero","통계만 초기화");
    obs_properties_add_group(p,"details","누적 통계",OBS_GROUP_NORMAL,details);
    button(p,"help","도움말");
    note(p,"answers",quickHelp);
    auto *f=static_cast<Filter*>(data);
    show(p,"advanced",f && f->expanded);
    show(p,"details",f && f->expanded && f->statisticsOpen);
    show(p,"answers",f && f->helpOpen);
    show(p,"x",false);
    status(p,f);
    return p;
}
}
bool obs_module_load(void) {
    obs_source_info info{};
    info.id=ntFilterId;
    info.type=OBS_SOURCE_TYPE_FILTER;
    info.output_flags=OBS_SOURCE_AUDIO;
    info.get_name=[](void*) {return "NoisyTyping · 타건음 마스킹 (실험용)";};
    info.create=[](obs_data_t *s,obs_source_t *source)->void* {
        auto *f=new(std::nothrow) Filter(source);
        if(f) update(f,s);
        return f;
    };
    info.destroy=[](void *p){delete static_cast<Filter*>(p);};
    info.get_defaults=[](obs_data_t *s) {
        obs_data_set_default_int(s,"strength",65);
        obs_data_set_default_int(s,"density",60);
        obs_data_set_default_int(s,"sense",100);
        obs_data_set_default_bool(s,"hint",false);
    };
    info.update=update;
    info.filter_audio=process;
    info.get_properties=properties;
    obs_register_source(&info);
    registerPanel();
    return true;
}
void obs_module_unload(void) { unregisterPanel(); }
