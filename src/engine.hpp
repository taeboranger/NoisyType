#pragma once
#include <array>
#include <cstddef>
#include <cstdint>

namespace nt {
// Fixed time base of the V6 detector and persisted beta.2 calibration format.
constexpr int rate = 48000;
constexpr bool supportedRate(int hz) { return hz>=8000 && hz<=192000; }
enum Mode { live, room, speech, mouse, typing, talking, bypass };
struct Profile {
    int n = 0;
    float color = 0, body = 0, level = 0;
    void add(float c, float b, float p);
};
struct Stats {
    int hits = 0, early = 0, hints = 0, plays = 0;
    int updates = 0, doubles = 0;
    int64_t limited = 0, mixed = 0;
    double mixedSeconds = 0;
};
struct Settings {
    Mode mode = live;
    float strength = .65f, sensitivity = 1;
    bool keyboard = false, requireActivity = false;
    float density = .60f;
};
class Engine {
public:
    explicit Engine(uint32_t seed) : state(seed ? seed : 1), partsState(state ^ 0x714b569du) {
        if(!partsState) partsState=1;
    }
    // Planar OBS frames. Rate conversion never touches the dry signal.
    void process(float *left, float *right, int frames, Settings s, float *added = nullptr,
                 float *addedRight = nullptr, int hz = rate);
    Profile profile[6]{};
    Stats stats{};
    // Read-only observations for the host. Cleared on each process call.
    float detectedPeak=0, addedPeak=0;
    int capturedMs() const { return elapsed/(rate/1000); }
    float levelRatio() const {
        return ageMs && profile[typing].level>0 ? recentPeak/(4.f*profile[typing].level) : 0.f;
    }
    void clearPending();
    void clearCalibration();
    static constexpr int minimumClips=4;
    static constexpr int capacity=96;
    int clipCount() const { return used; }
    bool capturing() const { return mode==typing && elapsed<captureLimit && used<capacity; }
    void restartTyping();
private:
    float random();
    static constexpr int pre=96, length=1920, captureLimit=rate*10;
    using Stereo=std::array<float,2>;
    // Short, causal sample-rate converters. No allocation on the audio thread.
    struct Converter {
        std::array<Stereo, 160> history{};
        int pos=0, radius=0;
        float scale=1;
        void configure(int from,int to);
        void push(Stereo v);
        Stereo read(float lag) const;
    } analysis, mask;
    int inputRate=0, remainder=0;
    bool stereo=false;
    void analyze(Stereo input,int end,Settings s);
    struct Clip {
        std::array<Stereo,length> samples{};
        float peak=0, body=0, tail=0, brightness=0;
    };
public:
    // Only explicitly collected clips and their detection baseline are portable.
    struct Calibration {
        static constexpr uint32_t version=0x4E540601;
        uint32_t format=version;
        int count=0;
        Profile baseline{};
        std::array<Clip,capacity> clips{};
        bool valid() const;
        size_t bytes() const;
    };
    void snapshot(Calibration &out) const;
    void restore(const Calibration &saved);
private:
    std::array<Clip,capacity> clips{};
    std::array<int,capacity> bag{};
    std::array<Stereo,length> mic{};
    int writePos=0, remaining=0, elapsed=0, used=0, available=0, last=-1;
    void eraseClips();
    void collect();
    int donor(int reference,int exclude,bool useTail);
    void play(int offset,float target,float tone=0,float strikeRms=0);
    // Only scalar features from confirmed events survive a live callback.
    float recentPeak=0, recentTone=0;
    int ageMs=0;
    void frame(int end, Settings s);
    uint32_t state, partsState;
    static constexpr int ring = 8192;
    std::array<Stereo, ring> fake{};
    int cursor = 0;
    Mode mode = live;
    struct Band {
        float prev = 0, slow = 0, prevDiff = 0;
    } band[2];
    struct Features {
        float total = 0, mid = 0, high = 0, peak = 0, detail = 0;
        void merge(const Features &f);
    } now{}, attack{}, tail{};
    struct StrikeLevels {
        // Six 1 ms energy readings, then one scalar per 40 ms. No live audio.
        struct Power { float total=0,mid=0; };
        std::array<Power,6> window{};
        std::array<float,16> recent{};
        int next=0,elapsed=0,slot=0;
        float loudest=0,quietest=1;
        void tick(const Features &f,bool eligible);
        float match(float current) const;
    } levels;
    float floor = .00008f, base = .00008f, attackFloor = 0;
    int phase = 0, leftMs = 0, refractory = 0;
    bool hint = false;
};
}
