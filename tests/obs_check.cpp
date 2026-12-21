#include <obs-module.h>
#include "../src/activity.hpp"
#include "../src/host.hpp"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>
#define CHECK(x) do { if(!(x)) {fprintf(stderr,"FAILED line %d: %s\n",__LINE__,#x); return 1;} } while(0)
static std::vector<float> captured;
static void capture(void*,obs_source_t*,const audio_data *a,bool) {
    auto *p=reinterpret_cast<const float*>(a->data[0]);
    captured.assign(p,p+a->frames);
}
int main(int argc,char **argv) {
    CHECK(_wputenv_s(L"LOCALAPPDATA",std::filesystem::absolute("build/test-obs").c_str())==0);
    // Mirror OBS's executable directory when loading plugins from the test host.
    wchar_t obsPath[32768]{};
    CHECK(GetModuleFileNameW(GetModuleHandleW(L"obs.dll"),obsPath,32768));
    CHECK(AddDllDirectory(std::filesystem::path(obsPath).parent_path().c_str()));
    CHECK(obs_startup("en-US",nullptr,nullptr));
    const uint32_t hz=argc>3 ? uint32_t(std::atoi(argv[3])) : 48000;
    const auto layout=argc>4 && std::string(argv[4])=="mono" ? SPEAKERS_MONO : SPEAKERS_STEREO;
    obs_audio_info audio{hz,layout};
    CHECK(obs_reset_audio(&audio));
    obs_module_t *mod=nullptr;
    auto path=std::filesystem::absolute(argc>1 ? argv[1] : "build/Release/NoisyTyping.dll").u8string();
    CHECK(obs_open_module(&mod,path.c_str(),".")==MODULE_SUCCESS);
    CHECK(obs_init_module(mod));
    obs_source_info gen{};
    gen.id="nt_test_source"; gen.type=OBS_SOURCE_TYPE_INPUT; gen.output_flags=OBS_SOURCE_AUDIO;
    gen.get_name=[](void*){return "Generator";};
    gen.create=[](obs_data_t*,obs_source_t *s)->void* {return s;};
    gen.destroy=[](void*){};
    obs_register_source(&gen);
    auto *src=obs_source_create_private(gen.id,"generator",nullptr);
    auto *filter=obs_source_create_private(ntFilterId,"test",nullptr);
    CHECK(src && filter && (obs_source_get_output_flags(filter)&OBS_SOURCE_AUDIO));
    obs_source_filter_add(src,filter);
    obs_source_add_audio_capture_callback(src,capture,nullptr);
    auto *props=obs_source_properties(filter);
    CHECK(props);
    auto press=[&](const char *key){return obs_property_button_clicked(obs_properties_get(props,key),filter);};
    auto visible=[&](const char *key){return obs_property_visible(obs_properties_get(props,key));};
    auto desc=[&](const char *key){return std::string(obs_property_description(obs_properties_get(props,key)));};
    CHECK(visible("m4") && !visible("m0") && !visible("m6"));
    CHECK(!visible("advanced") && !visible("details") && !visible("x"));
    CHECK(!visible("density") && !visible("stats") && !visible("answers"));
    CHECK(press("help") && visible("answers") && !visible("advanced"));
    CHECK(desc("answers").find("‘켜기’")!=std::string::npos && press("help") && !visible("answers"));
    CHECK(press("more") && visible("advanced") && !obs_properties_get(props,"require"));
    CHECK(desc("density").find("한 번 더")!=std::string::npos);
    CHECK(std::string(obs_property_long_description(obs_properties_get(props,"sense"))).find("낮추면")!=std::string::npos);
    CHECK(visible("density") && visible("stats"));
    CHECK(press("erase") && visible("x") && !visible("erase"));
    CHECK(press("more") && !visible("advanced") && !visible("x"));
    auto *settings=obs_source_get_settings(filter);
    CHECK(obs_properties_get(props,"density") && obs_data_get_int(settings,"density")==60);
    obs_data_set_int(settings,"strength",0);
    obs_properties_apply_settings(props,settings);
    CHECK(visible("muted"));
    obs_data_set_int(settings,"strength",65);
    obs_data_set_int(settings,"density",0);
    obs_data_set_bool(settings,"hint",true);
    // A legacy hint-only scene must now gate playback on recent keyboard activity.
    obs_data_set_bool(settings,"require",false);
    obs_properties_apply_settings(props,settings);
    CHECK(!obs_properties_get(props,"require") && !visible("muted"));
    obs_source_update(filter,settings);
    obs_data_release(settings);
    nt::Activity activity;
    CHECK(activity.expires);
    activity.heartbeat();
    // No real keyboard or mic access. Simulate the opt-in helper's heartbeat.
    std::vector<float> in(hz/50);
    obs_source_audio a{};
    a.frames=hz/50; a.samples_per_sec=hz; a.speakers=layout;
    a.format=AUDIO_FORMAT_FLOAT_PLANAR;
    a.data[0]=a.data[1]=reinterpret_cast<uint8_t*>(in.data());
    auto run=[&](){
        captured.clear();
        a.timestamp+=20000000;
        obs_source_output_audio(src,&a);
        return captured==in;
    };
    CHECK(run());
    for(size_t i=hz/480;i<in.size();++i) {
        float sample=float(i-hz/480)*48000.f/hz;
        if(sample<700) in[i]=.12f*std::sin(.48f*sample)*std::exp(-sample/140.f);
    }
    CHECK(press("m4"));
    CHECK(desc("m0")=="켜기");
    CHECK(visible("m0") && visible("strength") && !visible("density"));
    CHECK(press("m0") && desc("state").find("샘플 부족")!=std::string::npos);
    const auto tap=in;
    for(int i=0;i<12;i++) {
        std::copy(tap.begin(),tap.end(),in.begin());
        CHECK(run());
        std::fill(in.begin(),in.end(),0.f);
        for(int j=0;j<4;j++) CHECK(run());
    }
    std::copy(tap.begin(),tap.end(),in.begin());
    CHECK(press("m0"));
    CHECK(!visible("m4") && !visible("m0") && visible("m6") && visible("strength"));
    CHECK(run());
    CHECK(desc("m6")=="끄기" && press("m6") && run());
    CHECK(desc("state").find("Noisy Typing 꺼짐")!=std::string::npos && desc("m0")=="켜기" && press("m0"));
    activity.heartbeat();
    activity.signal();
    CHECK(!run() && captured.size()==in.size());
    CHECK(press("more") && press("stats") && visible("details") && visible("advanced"));
    CHECK(press("refresh"));
    std::string status=desc("numbers");
    printf("%s\n",status.c_str());
    char expected[40];
    std::snprintf(expected,sizeof(expected),"%.6g kHz",hz/1000.);
    CHECK(status.find(expected)!=std::string::npos);
    CHECK(status.find("키보드 보조 1회")!=std::string::npos);
    CHECK(status.find(argc>2 ? argv[2] : "V6")!=std::string::npos);
    CHECK(status.find("두 번째 추가음 0회")!=std::string::npos);
    CHECK(status.find("추가음 예약 1회")!=std::string::npos);
    CHECK(desc("state").find("Noisy Typing 켜짐")!=std::string::npos);
    CHECK(press("zero"));
    std::fill(in.begin(),in.end(),0.f);
    for(int j=0;j<8;j++) run();
    CHECK(press("refresh"));
    status=desc("numbers");
    CHECK(status.find("추가음 예약 0회")!=std::string::npos);
    CHECK(desc("state").find("Noisy Typing 켜짐")!=std::string::npos);
    std::copy(tap.begin(),tap.end(),in.begin());
    activity.heartbeat();
    activity.signal();
    CHECK(!run());
    CHECK(press("stats") && visible("advanced") && !visible("details"));
    CHECK(press("m2") && visible("m0") && visible("advanced"));
    CHECK(visible("more") && visible("density") && visible("stats"));
    obs_properties_destroy(props);
    props=obs_source_properties(filter);
    CHECK(props && visible("advanced") && visible("density"));
    CHECK(press("m0") && visible("m6"));
    CHECK(press("erase") && visible("x"));
    CHECK(press("x") && run() && visible("advanced") && !visible("x"));
    CHECK(press("more") && !visible("advanced"));
    CHECK(press("refresh"));
    CHECK(std::string(obs_property_description(obs_properties_get(props,"state"))).find("샘플 0개")!=std::string::npos);
    CHECK(press("m6") && run());
    obs_properties_destroy(props);
    obs_source_remove_audio_capture_callback(src,capture,nullptr);
    obs_source_filter_remove(src,filter);
    obs_source_release(filter);
    obs_source_release(src);
    obs_shutdown();
    puts("libobs integration PASS");
}
