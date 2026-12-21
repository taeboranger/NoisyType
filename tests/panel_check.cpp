#include "../src/obs.cpp"
#include <QFile>
#include <QPixmap>
#include <QKeyEvent>
#include <QScrollBar>
#include <filesystem>
#define VERIFY(x) do { if(!(x)){fprintf(stderr,"FAILED line %d: %s\n",__LINE__,#x);return 1;} } while(0)

int main(int argc,char **argv) {
    VERIFY(_wputenv_s(L"LOCALAPPDATA",std::filesystem::absolute("build/test-panel").c_str())==0);
    QApplication app(argc,argv);
    VERIFY(obs_startup("en-US",nullptr,nullptr));
    obs_audio_info audio{48000,SPEAKERS_STEREO};
    VERIFY(obs_reset_audio(&audio) && obs_module_load());
    obs_source_info gen{};
    gen.id="nt_panel_source"; gen.type=OBS_SOURCE_TYPE_INPUT; gen.output_flags=OBS_SOURCE_AUDIO;
    gen.get_name=[](void*){return "Generator";};
    gen.create=[](obs_data_t*,obs_source_t *s)->void* {return s;};
    gen.destroy=[](void*){};
    obs_register_source(&gen);
    {
        QDockWidget dock;
        dock.setAttribute(Qt::WA_DontShowOnScreen);
        auto path=QString("build/check-settings.ini");
        {
            QSettings legacy(path,QSettings::IniFormat);
            legacy.clear();
            legacy.setValue("settings/2/strength",69);
            legacy.setValue("settings/2/density",55);
            legacy.setValue("settings/2/sense",105);
            legacy.setValue("settings/2/hint",true);
            legacy.setValue("settings/2/require",false);
        }
        panel=new Panel(path);
        dock.setWidget(panel);
        dock.resize(384,302);
        dock.show(); app.processEvents();
        auto button=[](const char *key){return panel->findChild<QPushButton*>(key);};
        auto typeAfterClick=[&](QAbstractButton *b) {
            // Include the case in which the clicked button was already focused.
            b->setFocus(Qt::MouseFocusReason);
            b->click();
            app.processEvents();
            for(int key:{Qt::Key_A,Qt::Key_Space,Qt::Key_Return,Qt::Key_B,Qt::Key_Space,Qt::Key_Space}) {
                QWidget *target=dock.focusWidget();
                if(!target) target=panel;
                for(auto type:{QEvent::KeyPress,QEvent::KeyRelease}) {
                    QKeyEvent event(type,key,Qt::NoModifier);
                    QApplication::sendEvent(target,&event);
                }
            }
            app.processEvents();
        };
        VERIFY(button("start") && !button("start")->isEnabled());
        auto *answers=panel->findChild<QLabel*>("answers");
        auto *extras=panel->findChild<QWidget*>("advanced");
        VERIFY(answers && extras && !answers->isVisible() && !extras->isVisible());
        VERIFY(button("help")->isEnabled());
        button("help")->click();
        VERIFY(answers->isVisible() && !button("start")->isVisible());
        button("help")->click();
        VERIFY(!answers->isVisible() && !extras->isVisible());
        auto *src=obs_source_create(gen.id,"마이크 / 오디오 인터페이스",nullptr,nullptr);
        auto *src2=obs_source_create(gen.id,"보조 마이크",nullptr,nullptr);
        auto *filter=obs_source_create_private(ntFilterId,"NoisyTyping · Test",nullptr);
        auto *extra=obs_source_create_private(ntFilterId,"NoisyTyping · Test",nullptr);
        VERIFY(src && filter && src2 && extra);
        obs_source_filter_add(src,filter);
        obs_source_filter_add(src2,extra);
        auto *f=static_cast<Filter*>(obs_obj_get_data(filter));
        auto *other=static_cast<Filter*>(obs_obj_get_data(extra));
        auto *props=obs_source_properties(filter);
        VERIFY(obs_properties_get(props,"panel"));
        VERIFY(obs_property_button_clicked(obs_properties_get(props,"panel"),filter));
        obs_properties_destroy(props);
        VERIFY(panel->findChild<QComboBox*>("sources")->count()==2);
        auto *slider=panel->findChild<QSlider*>("strength");
        VERIFY(slider->isVisible() && !button("save")->isVisible());
        typeAfterClick(button("more"));
        printf("Advanced open after click and typing: %d\n",int(extras->isVisible()));
        VERIFY(button("save")->isVisible() && extras->isVisible());
        auto *tip=panel->findChild<QLabel*>("senseHelp");
        VERIFY(tip && tip->isVisible() && tip->text()=="?" && tip->toolTip().contains("높이면")
               && tip->toolTip().contains("낮추면") && tip->toolTip().contains("놓칠"));
        VERIFY(!panel->findChild<QCheckBox*>("require"));
        VERIFY(panel->findChild<QSlider*>("density")->accessibleName().contains("한 번 더"));
        slider->setValue(78);
        VERIFY(f->strength==78 && other->strength==65);
        button("save")->click();
        auto *slot=panel->findChild<QComboBox*>("slot");
        VERIFY(slot->count()==4 && slot->itemText(3)=="이전 샘플");
        auto *editor=panel->findChild<QLineEdit*>("presetName");
        button("renamePreset")->click();
        VERIFY(editor && editor->isVisible() && !slot->isVisible());
        editor->setText("  ");
        VERIFY(!button("acceptName")->isEnabled());
        editor->setText("프리셋 2");
        button("acceptName")->click();
        VERIFY(editor->isVisible() && slot->currentText()=="프리셋 1");
        editor->setText("  게임 방송  ");
        button("acceptName")->click();
        VERIFY(slot->isVisible() && slot->currentText()=="게임 방송");
        slot->setCurrentIndex(1); panel->tick();
        VERIFY(!button("load")->isEnabled());
        button("renamePreset")->click();
        editor->setText("새 이름"); button("cancelName")->click();
        VERIFY(slot->currentText()=="프리셋 2");
        button("renamePreset")->click();
        editor->setText("노래 방송");
        QKeyEvent enter(QEvent::KeyPress,Qt::Key_Return,Qt::NoModifier);
        QApplication::sendEvent(editor,&enter);
        VERIFY(slot->currentText()=="노래 방송" && !editor->isVisible());
        slot->setCurrentIndex(2); button("load")->click();
        VERIFY(f->useHint && f->strength==69 && f->density==55 && f->sensitivity==105);
        slot->setCurrentIndex(0);
        slider->setValue(21); button("load")->click();
        VERIFY(f->strength==78 && other->strength==65);
        auto *hint=panel->findChild<QCheckBox*>("hint");
        typeAfterClick(hint);
        VERIFY(f->useHint && !other->useHint); hint->click();
        button("more")->click();
        VERIFY(!hint->isVisible() && !extras->isVisible());
        std::vector<float> in(960);
        obs_source_audio a{};
        a.frames=960; a.samples_per_sec=48000; a.speakers=SPEAKERS_STEREO;
        a.format=AUDIO_FORMAT_FLOAT_PLANAR;
        a.data[0]=a.data[1]=reinterpret_cast<uint8_t*>(in.data());
        bool added=false,detected=false;
        auto run=[&](int frames,bool varied=false) {
            for(int i=0;i<frames;i++) {
                std::fill(in.begin(),in.end(),0.f);
                bool tap=varied ? i%47<34 && ((i*31)%11)<3 : i%5==0;
                if(tap) for(int j=0;j<700;j++)
                    in[100+j]=(.012f+.012f*(i%13))*std::sin(.48f*j)*std::exp(-j/140.f);
                a.timestamp+=20000000;
                obs_source_output_audio(src,&a);
                added|=f->monitor.mix>0; detected|=f->monitor.strike>0;
                if((i%5)==1 || (i%5)==4) panel->tick();
            }
            app.processEvents();
        };
        auto shot=[&](const char *file){
            // Let the outer scroll area resize after the nested layout changes.
            app.processEvents();
            app.processEvents();
            return panel->grab().save(QString("build/")+file+".png");
        };
        run(10);
        VERIFY(shot("panel-ready"));
        VERIFY(button("power")->isVisible() && !button("power")->isEnabled());
        VERIFY(!button("finish") && button("power")->text()=="켜기");
        auto *state=panel->findChild<QLabel*>("state");
        VERIFY(state->text()=="Noisy Typing 꺼짐");
        typeAfterClick(button("start"));
        VERIFY(f->mode==nt::typing && !button("power")->isEnabled());
        run(250);
        VERIFY(f->monitor.ms==5000 && f->clips>=4 && !added);
        VERIFY(shot("panel-capture"));
        typeAfterClick(button("more"));
        run(250);
        VERIFY(!f->capturing && button("power")->isEnabled() && extras->isVisible());
        auto waitForDisk=[&](){
            for(int i=0;i<500 && f->previous.busy();i++) Sleep(10);
            panel->tick();
            return !f->previous.busy();
        };
        VERIFY(waitForDisk() && f->previous.count()==f->clips && !other->previous.count());
        slot->setCurrentIndex(3);
        VERIFY(button("load")->isEnabled() && button("save")->text()=="삭제" && !button("renamePreset")->isVisible());
        slot->setCurrentIndex(0);
        VERIFY(f->mode==nt::typing && !added && button("power")->text()=="켜기");
        button("more")->click();
        VERIFY(shot("panel-apply"));
        VERIFY(panel->verticalScrollBar()->value()==0);
        typeAfterClick(button("power"));
        VERIFY(f->mode==nt::live);
        run(200,true);
        VERIFY(f->plays>0 && added && detected);
        VERIFY(shot("panel-live"));
        button("help")->click();
        VERIFY(shot("panel-help-compact"));
        dock.resize(384,510);
        VERIFY(shot("panel-help"));
        VERIFY(f->mode==nt::live && f->strength==78);
        button("help")->click();
        typeAfterClick(button("more"));
        dock.resize(384,802);
        run(200,true);
        VERIFY(extras->isVisible() && f->mode==nt::live);
        VERIFY(button("power")->isVisible() && button("power")->text()=="끄기");
        VERIFY(state->text()=="Noisy Typing 켜짐");
        VERIFY(shot("panel-advanced"));
        button("renamePreset")->click();
        VERIFY(shot("panel-rename"));
        button("cancelName")->click();
        dock.hide(); dock.show(); app.processEvents();
        VERIFY(extras->isVisible() && !answers->isVisible() && f->strength==78);
        button("more")->click();
        dock.resize(328,302);
        VERIFY(shot("panel-small"));
        button("more")->click();
        app.processEvents();
        VERIFY(shot("panel-more-small"));
        VERIFY(extras->isVisible());
        run(550,true);
        panel->verticalScrollBar()->setValue(panel->verticalScrollBar()->maximum());
        VERIFY(shot("panel-advanced-small"));
        VERIFY(panel->horizontalScrollBar()->maximum()==0);
        VERIFY(extras->isVisible() && f->mode==nt::live);
        button("more")->click();
        obs_source_set_enabled(filter,false); panel->tick();
        VERIFY(!button("power")->isEnabled() && !button("start")->isEnabled());
        obs_source_set_enabled(filter,true); panel->tick();
        VERIFY(button("power")->isEnabled());
        const int samples=f->clips;
        typeAfterClick(button("power")); VERIFY(f->mode==nt::bypass && state->text()=="Noisy Typing 꺼짐");
        added=false;run(50);VERIFY(!added);
        VERIFY(button("power")->text()=="켜기" && shot("panel-off"));
        typeAfterClick(button("power")); VERIFY(f->mode==nt::live);
        run(50); VERIFY(added && samples==f->clips && state->text()=="Noisy Typing 켜짐");
        button("start")->click(); VERIFY(f->mode==nt::live);
        button("start")->click(); VERIFY(f->mode==nt::typing);
        run(80); VERIFY(f->capturing && f->clips>=4 && f->clips<samples);
        button("start")->click(); VERIFY(f->mode==nt::bypass);
        run(5); VERIFY(f->clips==samples && f->restored);
        // A silent take must not replace the last successful take.
        button("start")->click(); button("start")->click();
        std::fill(in.begin(),in.end(),0.f);
        for(int i=0;i<501;i++) {
            a.timestamp+=20000000;
            obs_source_output_audio(src,&a);
        }
        panel->tick();
        VERIFY(f->clips==0 && f->previous.count()==samples && !f->capturing);
        button("more")->click();
        slot->setCurrentIndex(3);
        button("load")->click();
        run(5);
        VERIFY(f->clips==samples && f->mode==nt::bypass && f->restored && f->strength==78);
        auto before=std::make_unique<nt::Engine::Calibration>();
        f->engine.snapshot(*before);
        VERIFY(before->valid());
        auto filename=SampleHistory::path(obs_source_get_uuid(filter));
        VERIFY(QFile::exists(filename) && filename.contains("test-panel"));
        auto *serialized=obs_save_source(filter);
        VERIFY(serialized);
        obs_source_filter_remove(src,filter); obs_source_release(filter);
        obs_wait_for_destroy_queue();
        // Recreate through the same UUID-bearing libobs scene format used at startup.
        filter=obs_load_private_source(serialized);
        VERIFY(filter && filename==SampleHistory::path(obs_source_get_uuid(filter)));
        obs_source_filter_add(src,filter);
        f=static_cast<Filter*>(obs_obj_get_data(filter));
        panel->choose(f);
        VERIFY(f->restored && f->clips==samples && f->mode==nt::bypass && slot->currentText()=="이전 샘플");
        auto after=std::make_unique<nt::Engine::Calibration>();
        f->engine.snapshot(*after);
        VERIFY(after->valid() && before->bytes()==after->bytes() &&
               std::memcmp(before.get(),after.get(),after->bytes())==0);
        added=false; run(10); VERIFY(!added && button("power")->isEnabled());
        button("power")->click();run(200,true);VERIFY(added);
        // A short, explicitly accepted calibration replaces the old set.
        button("start")->click();button("start")->click();run(80);
        const int fewer=f->clips;
        VERIFY(fewer>=4 && fewer<samples);
        button("power")->click();run(3);
        VERIFY(waitForDisk() && f->previous.count()==fewer);
        button("save")->click();VERIFY(button("save")->text()=="삭제 확인");
        button("save")->click();run(5);
        VERIFY(waitForDisk() && !QFile::exists(filename) && f->clips==0 && !f->previous.count());
        VERIFY(!button("load")->isEnabled() && !button("power")->isEnabled() && !other->previous.count());
        obs_data_release(serialized);
        QFile broken(filename);
        VERIFY(broken.open(QIODevice::WriteOnly) && broken.write("invalid",7)==7);
        broken.close();
        {
            auto bad=std::make_unique<Filter>(filter);
            VERIFY(!bad->restored && !bad->clips && bad->previous.error());
            bad->previous.erase();
        }
        VERIFY(!QFile::exists(filename));
        puts("Previous samples: cancel, silent take, scene reload, replay, replacement, erase, corrupt file PASS");
        button("more")->click();
        obs_source_filter_remove(src,filter); obs_source_release(filter);
        for(int i=0;i<22;i++) panel->tick();
        VERIFY(panel->findChild<QComboBox*>("sources")->count()==1);
        VERIFY(!panel->findChild<QComboBox*>("sources")->isVisible());
        VERIFY(shot("panel-single"));
        obs_source_filter_remove(src2,extra);obs_source_release(extra);
        for(int i=0;i<22;i++) panel->tick();
        VERIFY(!button("start")->isEnabled());
        obs_source_release(src);obs_source_release(src2);
    }
    VERIFY(!panel);
#ifdef NT_FREECSHOT
    VERIFY(panelAvailable());
    openPanel(nullptr);
    VERIFY(panel && panel->isWindow() && panel->isVisible() && !panel->testAttribute(Qt::WA_QuitOnClose));
    panel->close();
    QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
    VERIFY(!panel);
    openPanel(nullptr);
    unregisterPanel();
    VERIFY(!panel);
    puts("FreecShot panel open, close, reopen and unload PASS");
#endif
    {
        Panel restored("build/check-settings.ini");
        VERIFY(restored.findChild<QComboBox*>("slot")->itemText(0)=="게임 방송");
        VERIFY(restored.findChild<QComboBox*>("slot")->itemText(1)=="노래 방송");
    }
    obs_shutdown();
    puts("Qt panel integration PASS");
}
