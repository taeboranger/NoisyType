#pragma once
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QUuid>
#include <windows.h>
#include <dpapi.h>
#include <atomic>
#include <cstring>
#include <thread>
#include <type_traits>
#pragma comment(lib, "crypt32.lib")

// One latest successful calibration per OBS filter. Never put audio in
// exportable scene settings or the shared preset INI.
class SampleHistory {
    using Bank=nt::Engine::Calibration;
    static_assert(std::is_trivially_copyable_v<Bank> && std::is_standard_layout_v<Bank>);
    enum State { empty, copying, pending, saved, failed, unreadable, erasing, eraseFailed };
    std::atomic<State> state{empty};
    std::atomic<int> size{0};
    const QString file;
    Bank bank;
    HANDLE wake=CreateEventW(nullptr,FALSE,FALSE,nullptr);
    std::atomic<bool> stopping{false};
    std::thread worker;

    bool read() {
        QFile in(file);
        if(!in.open(QIODevice::ReadOnly) || in.size()<=0 || in.size()>qint64(sizeof(Bank))+65536) return false;
        auto data=in.read(sizeof(Bank)+65536);
        DATA_BLOB encrypted{DWORD(data.size()),reinterpret_cast<BYTE*>(data.data())},plain{};
        if(!CryptUnprotectData(&encrypted,nullptr,nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&plain))
            return false;
        bool ok=plain.cbData>=offsetof(Bank,clips) && plain.cbData<=sizeof(Bank);
        if(ok) {
            std::memcpy(&bank,plain.pbData,plain.cbData);
            ok=bank.count>=nt::Engine::minimumClips && bank.count<=nt::Engine::capacity &&
               bank.bytes()==plain.cbData && bank.valid();
        }
        SecureZeroMemory(plain.pbData,plain.cbData);
        LocalFree(plain.pbData);
        return ok;
    }
    bool write() {
        if(file.isEmpty() || !bank.valid() || !QDir().mkpath(QFileInfo(file).absolutePath())) return false;
        DATA_BLOB plain{DWORD(bank.bytes()),reinterpret_cast<BYTE*>(&bank)},encrypted{};
        if(!CryptProtectData(&plain,nullptr,nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&encrypted))
            return false;
        QSaveFile out(file);
        bool ok=out.open(QIODevice::WriteOnly) &&
            out.write(reinterpret_cast<const char*>(encrypted.pbData),encrypted.cbData)==encrypted.cbData &&
            out.commit();
        LocalFree(encrypted.pbData);
        return ok;
    }
    void drain() {
        // Only this worker touches the disk after initialization. A deletion
        // requested during a save wins, even if OBS immediately closes.
        for(;;) {
            State job=state.load();
            if(job==pending) {
                bool ok=write();
                state.compare_exchange_strong(job,ok?saved:failed);
            } else if(job==erasing) {
                bool ok=file.isEmpty() || !QFile::exists(file) || QFile::remove(file);
                state=ok?empty:eraseFailed;
            } else return;
        }
    }
public:
    static QString path(const char *uuid) {
        auto root=qEnvironmentVariable("LOCALAPPDATA");
        auto id=QUuid(QString::fromUtf8(uuid));
        if(root.isEmpty() || id.isNull()) return {};
        return QDir(root).filePath(NT_STORAGE "/Samples/"+id.toString(QUuid::WithoutBraces)+".ntc");
    }
    explicit SampleHistory(const char *uuid) : file(path(uuid)) {
        if(!file.isEmpty() && QFile::exists(file)) {
            if(read()) { size=bank.count; state=saved; }
            else state=unreadable;
        }
        if(wake) {
            try {
                worker=std::thread([this] {
                    do {
                        WaitForSingleObject(wake,INFINITE);
                        drain();
                    } while(!stopping);
                    drain();
                });
            } catch(...) { CloseHandle(wake); wake=nullptr; }
        }
    }
    ~SampleHistory() {
        if(wake) {
            stopping=true;
            SetEvent(wake);
            worker.join();
            CloseHandle(wake);
        }
        SecureZeroMemory(&bank,sizeof(bank));
    }
    int count() const {return state==saved?size.load():0;}
    bool busy() const {auto s=state.load(); return s==copying || s==pending || s==erasing;}
    const char *error() const {
        switch(state.load()) {
            case failed: return "이전 샘플 저장 실패 · 현재 보정은 계속 쓸 수 있어요.";
            case unreadable: return "이전 샘플을 읽지 못했어요. 다시 보정하세요.";
            case eraseFailed: return "저장된 파일을 지우지 못했어요. 삭제를 다시 시도하세요.";
            default: return nullptr;
        }
    }
    // Called only at calibration completion on the audio thread. No file
    // operations, locks, allocation, or waiting for the storage thread.
    void capture(const nt::Engine &engine,const std::atomic<bool> &cancelled) {
        if(engine.clipCount()<nt::Engine::minimumClips) return;
        State old=state.load();
        if(old==pending || old==copying || old==erasing || !state.compare_exchange_strong(old,copying)) return;
        if(cancelled) {
            State expected=copying;
            state.compare_exchange_strong(expected,empty);
            return;
        }
        engine.snapshot(bank);
        size=bank.count;
        State expected=copying;
        if(state.compare_exchange_strong(expected,wake?pending:failed) && wake) SetEvent(wake);
    }
    bool restore(nt::Engine &engine) const {
        if(state!=saved) return false;
        engine.restore(bank);
        return true;
    }
    void erase() {
        state=erasing;
        if(wake) SetEvent(wake);
        else drain();
    }
};
