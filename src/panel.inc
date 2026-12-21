// Included inside the OBS adapter's anonymous namespace.
class Panel final : public QScrollArea {
    std::vector<Target> targets;
    QTimer clock;
    int ticks=0;
    Weak active;
    ULONGLONG confirmUntil=0, noticeUntil=0, mixedUntil=0;
    ULONGLONG deleteUntil=0;
    static constexpr int previousSlot=3;
    QSettings presets;
    QWidget *body=new QWidget;
    QWidget *controls=new QWidget, *advanced=new QWidget;
    QPushButton *help=new QPushButton("도움말"), *more=new QPushButton("고급 설정  ▾");
    QLabel *answers=new QLabel(quickHelp);
    QComboBox *sources=new QComboBox, *slot=new QComboBox;
    QLineEdit *presetName=new QLineEdit;
    QPushButton *renamePreset=new QPushButton("이름 변경"), *acceptName=new QPushButton("확인"),
                *cancelName=new QPushButton("취소");
    QLabel *state=new QLabel, *environment=new QLabel, *count=new QLabel, *guide=new QLabel,
           *helper=new QLabel, *notice=new QLabel;
    Scope *scope=new Scope;
    QProgressBar *progress=new QProgressBar;
    QPushButton *power=new QPushButton, *start=new QPushButton,
                *save=new QPushButton("저장"), *load=new QPushButton("불러오기");
    struct Control {
        const char *key,*name;
        int lo,hi;
        QSlider *slider=new QSlider(Qt::Horizontal);
        QLabel *value=new QLabel;
    } knobs[3]={{"strength","추가음 크기",0,100},{"density",repeatLabel,0,100},{"sense","감지 민감도",50,160}};
    QCheckBox *hint=new QCheckBox("키보드 보조");
    bool syncing=false;
    QVBoxLayout *layout=new QVBoxLayout(controls);
    QVBoxLayout *extras=new QVBoxLayout(advanced);

    static void role(QWidget *w,const char *name) {w->setObjectName(name);}
    void row(std::initializer_list<QWidget*> widgets,int expand=0,QVBoxLayout *group=nullptr) {
        auto *line=new QHBoxLayout;
        line->setSpacing(9);
        int i=0;
        for(auto *w:widgets) line->addWidget(w,i++==expand?1:0);
        (group?group:layout)->addLayout(line);
    }
    Source current() const {
        return Source(active?obs_weak_source_get_source(active.get()):nullptr,obs_source_release);
    }
    void select(int i) {
        active=i>=0 && i<int(targets.size()) ? targets[i].filter : Weak{};
        confirmUntil=noticeUntil=mixedUntil=deleteUntil=0;
        scope->clear();
        auto s=current();
        if(auto *f=s?static_cast<Filter*>(obs_obj_get_data(s.get())):nullptr) {
            f->monitor.flush();
            if(!presetName->isHidden()) editName(false);
            slot->setCurrentIndex(f->restored?previousSlot:0);
        }
        refresh(false);
    }
    void scan(Filter *preferred=nullptr) {
        std::vector<Target> found;
        std::vector<Source> inputs;
        obs_enum_sources(Target::scan,&inputs);
        for(auto &src:inputs)
            if(src) obs_source_enum_filters(src.get(),Target::collect,&found);
        int index=found.empty()?-1:0;
        bool changed=targets.size()!=found.size();
        for(int i=0;i<int(found.size());++i) {
            auto &item=found[i];
            if(!changed && (targets[i].filter!=item.filter || targets[i].name!=item.name)) changed=true;
            if(preferred ? obs_obj_get_data(item.lock().get())==preferred : item.filter==active) index=i;
        }
        if(!changed && !preferred) return;
        targets=std::move(found);
        QSignalBlocker block(sources);
        sources->clear();
        for(auto &t:targets) sources->addItem(t.name);
        sources->setVisible(targets.size()>1);
        sources->setCurrentIndex(index);
        select(index);
    }
    void mode(int next) {
        auto src=current();
        auto *f=src?static_cast<Filter*>(obs_obj_get_data(src.get())):nullptr;
        if(!f) return;
        if(next==nt::typing && f->clips && GetTickCount64()>=confirmUntil) {
            confirmUntil=GetTickCount64()+4500;
        } else {
            if(next==nt::live && f->mode==nt::typing && f->clips<nt::Engine::minimumClips) return;
            confirmUntil=0;
            switchMode(*f,next);
            obs_source_update_properties(src.get());
        }
        refresh(false);
    }
    void apply() {
        if(syncing) return;
        auto src=current();
        if(!src) return;
        auto *config=obs_data_create();
        for(auto &k:knobs) obs_data_set_int(config,k.key,k.slider->value());
        obs_data_set_bool(config,"hint",hint->isChecked());
        obs_source_update(src.get(),config);
        obs_data_release(config);
        obs_source_update_properties(src.get());
        refresh(false);
    }
    static QString slotPath(int index) {return QString("settings/%1/").arg(index);}
    QString prefix() const {return slotPath(slot->currentIndex());}
    void editName(bool editing) {
        if(editing && slot->currentIndex()==previousSlot) return;
        slot->setVisible(!editing);
        renamePreset->setVisible(!editing);
        presetName->setVisible(editing);
        acceptName->setVisible(editing);
        cancelName->setVisible(editing);
        save->setEnabled(!editing);
        load->setEnabled(!editing && presets.contains(prefix()+"strength"));
        if(editing) {
            presetName->setText(slot->currentText());
            presetName->selectAll();
            presetName->setFocus();
        }
    }
    void commitName() {
        const QString name=presetName->text().trimmed();
        if(name.isEmpty() || presetName->isHidden() || slot->currentIndex()==previousSlot) return;
        const int index=slot->currentIndex();
        const int duplicate=slot->findText(name,Qt::MatchExactly);
        noticeUntil=GetTickCount64()+3000;
        if(duplicate>=0 && duplicate!=index) {
            notice->setText("이미 쓰는 이름이에요. 다른 이름을 입력하세요.");
            presetName->setFocus();
            return;
        }
        // Display names never participate in preset lookup.
        presets.setValue(slotPath(index)+"name",name);
        presets.sync();
        if(presets.status()!=QSettings::NoError) {
            notice->setText("이름을 저장하지 못했어요.");
            return;
        }
        slot->setItemText(index,name);
        notice->setText("프리셋 이름을 변경했어요.");
        editName(false);
        setFocus(Qt::OtherFocusReason);
    }
    void preset(bool write) {
        if(slot->currentIndex()==previousSlot) {
            auto src=current();
            auto *f=src?static_cast<Filter*>(obs_obj_get_data(src.get())):nullptr;
            if(!f || f->capturing || f->previous.busy()) return;
            auto now=GetTickCount64();
            if(write && now>=deleteUntil) {
                deleteUntil=now+4500;
                noticeUntil=0;
            } else {
                deleteUntil=0;
                noticeUntil=now+2500;
                if(write) {
                    f->forget();
                    notice->setText("보정을 지우고 추가음을 껐어요.");
                } else {
                    if(!f->previous.count()) return;
                    f->loadPrevious();
                    notice->setText("이전 샘플 선택 · ‘켜기’를 누르세요.");
                }
                obs_source_update_properties(src.get());
            }
            refresh(false);
            return;
        }
        const auto path=prefix();
        if(write) {
            for(auto &k:knobs) presets.setValue(path+k.key,k.slider->value());
            presets.setValue(path+"hint",hint->isChecked());
            presets.remove(path+"require");
            presets.sync();
        } else {
            if(!presets.contains(path+"strength")) return;
            syncing=true;
            for(auto &k:knobs) k.slider->setValue(presets.value(path+k.key).toInt());
            hint->setChecked(presets.value(path+"hint").toBool());
            syncing=false;
            apply();
        }
        noticeUntil=GetTickCount64()+2500;
        notice->setText(presets.status()!=QSettings::NoError?"프리셋 접근 실패":write?"설정을 저장했습니다":"설정을 불러왔습니다");
        refresh(false);
    }
    void refresh(bool advance) {
        auto s=current();
        auto *f=s?static_cast<Filter*>(obs_obj_get_data(s.get())):nullptr;
        auto now=GetTickCount64();
        controls->setEnabled(f!=nullptr);
        if(!f || sources->currentIndex()<0 || sources->currentIndex()>=int(targets.size())) {
            scope->clear();
            state->setText("필터 연결 대기"); count->clear(); environment->clear(); helper->clear();
            guide->setText("마이크의 필터 목록에 NoisyTyping을 추가하세요.");
            progress->setValue(0); power->setChecked(false); power->setText("켜기");
            power->setEnabled(false);
            start->setText("보정 시작 · 10초");
            notice->clear();
            for(auto &k:knobs) k.value->setText("—");
            return;
        }
        bool enabled=obs_source_enabled(s.get());
        bool supported=f->input!=InputState::unsupported;
        auto &meter=f->monitor;
        bool receiving=enabled && supported && meter.last && now<meter.last+650;
        if(advance) {
            bool watching=scope->isVisible();
            if(receiving && (watching?meter.mix.load():meter.mix.exchange(0))>0) mixedUntil=now+850;
            if(watching) {
                meter.watchUntil=now+250;
                scope->sample(receiving?&meter:nullptr);
            }
            if(!receiving) meter.flush();
        }
        int m=f->mode, n=f->clips;
        bool ready=n>=nt::Engine::minimumClips;
        bool typing=m==nt::typing, measuring=m!=nt::live && m!=nt::bypass;
        bool live=enabled && m==nt::live && ready && f->strength && supported;
        bool capturing=typing && f->capturing;
        bool confirm=now<confirmUntil;
        Source mic(obs_weak_source_get_source(targets[sources->currentIndex()].mic.get()),obs_source_release);
        const bool muted=mic && obs_source_muted(mic.get());
        const char *title=!enabled?NT_HOST_LABEL " 필터 꺼짐":!supported?"지원하지 않는 입력":!receiving?"입력 대기":
            typing?(capturing?"보정 중":ready?"보정 완료":"보정 다시 필요"):
            measuring?labels[m]:live?"Noisy Typing 켜짐":"Noisy Typing 꺼짐";
        state->setText(title);
        power->setEnabled(enabled && supported && ready && (!measuring || typing) && f->strength>0);
        power->setChecked(live);
        power->setText(live?"끄기":"켜기");
        count->setText(QString("감지 %1  ·  예약 %2").arg(f->hits.load()).arg(f->plays.load()));
        float ratio=meter.ratio;
        QString env="변화 대기";
        if(receiving && live && ratio>0) {
            double delta=20.*std::log10(ratio);
            env=QString("보정 대비 %1%2 dB").arg(delta>0?"+":"").arg(qRound(delta));
        }
        environment->setText(env);
        bool shift=receiving && live && ratio>0 && (ratio>2 || ratio<.5f);
        const QString color=shift?"color:#ffbf70":"color:#9fb1c8";
        if(environment->styleSheet()!=color) environment->setStyleSheet(color);
        start->setEnabled(enabled && supported && !f->previous.busy());
        start->setText(typing && capturing?"보정 중단":measuring && !typing?"측정 마치기":
            confirm?"다시 눌러 시작":ready?"다시 보정":typing?"다시 시도":"보정 시작 · 10초");
        progress->setValue(capturing ? meter.ms.load() : ready ? 10000 : 0);
        auto error=f->previous.error();
        QString tip;
        if(!enabled) tip=NT_HOST_LABEL " 필터 목록에서 필터를 켜세요.";
        else if(!supported) tip=NT_HOST_LABEL " 모노·스테레오 입력과 샘플 레이트(8~192 kHz)를 확인하세요.";
        else if(confirm) tip="다시 눌러 보정하세요. 성공하면 이전 샘플이 교체돼요.";
        else if(!receiving) tip="마이크 입력을 확인하세요. 소리가 들어오면 계속됩니다.";
        else if(typing && capturing) tip=QString("말없이 타이핑하세요  ·  %1초 남음  ·  %2개 수집").arg((10000-meter.ms+999)/1000).arg(n);
        else if(typing && !ready) tip="소리가 부족해요. ‘다시 시도’를 누르고 타이핑하세요.";
        else if(typing && error) tip=error;
        else if(typing) tip=f->strength?"‘켜기’를 누르면 방금 녹음한 소리를 사용해요.":"추가음 크기를 올린 뒤 ‘켜기’를 누르세요.";
        else if(measuring) tip="측정 중에는 원본이 통과합니다.";
        else if(!ready && error) tip=error;
        else if(!ready) tip="10초간 말없이 타이핑하세요. 보정 샘플은 이 PC에 자동 저장돼요.";
        else if(muted) tip=NT_HOST_LABEL "에서 이 마이크의 소리가 꺼져 있어요.";
        else if(!f->strength) tip="추가음 크기가 0%여서 원본만 통과합니다.";
        else if(shift) tip="키보드 소리 크기가 계속 달라지면 다시 보정하세요.";
        else if(!live && f->restored) tip="이전 샘플을 불러왔어요. ‘켜기’를 누르면 사용해요.";
        else if(!live) tip="‘켜기’를 누르면 기존 보정으로 다시 시작해요.";
        else if(now<mixedUntil) tip="방금 키보드 소리에 추가음을 섞었어요.";
        else tip="키보드 소리가 들리면 추가음을 섞어요.";
        guide->setText(tip);
        syncing=true;
        const int values[]={f->strength,f->density,f->sensitivity};
        for(int i=0;i<3;++i) {
            auto &k=knobs[i];
            if(!k.slider->isSliderDown()) k.slider->setValue(values[i]);
            k.value->setText(QString::number(k.slider->value())+"%");
        }
        hint->setChecked(f->useHint);
        helper->setText(!f->useHint?"마이크만 사용":f->activity.connected()?"입력이 있을 때만 작동":"앱 미연결 · 마이크만 사용");
        syncing=false;
        bool previous=slot->currentIndex()==previousSlot;
        bool exists=previous ? f->previous.count()>0 : presets.contains(prefix()+"strength");
        bool editable=presetName->isHidden();
        bool available=!previous || (!capturing && !f->previous.busy());
        renamePreset->setVisible(editable && !previous);
        save->setText(!previous?"저장":now<deleteUntil?"삭제 확인":"삭제");
        save->setEnabled(editable && available && (!previous || exists || f->previous.error()));
        load->setEnabled(editable && available && exists);
        if(previous && error) notice->setText(error);
        else if(previous && now<deleteUntil) notice->setText("현재 보정과 저장된 이전 샘플을 모두 지울까요?");
        else if(now>=noticeUntil) {
            if(!previous) notice->setText(exists?"설정 저장됨  ·  샘플은 ‘이전 샘플’에 자동 저장":"설정 프리셋  ·  샘플은 ‘이전 샘플’에 자동 저장");
            else if(f->previous.busy()) notice->setText("이전 샘플 처리 중…");
            else if(exists) notice->setText(QString("이전 샘플 %1개  ·  이 PC에 자동 저장됨").arg(f->previous.count()));
            else notice->setText("보정이 완료되면 이 PC에 자동 저장돼요.");
        }
    }
public:
    explicit Panel(const QString &settingsPath={})
        : presets(settingsPath.isEmpty()?QSettings(QSettings::IniFormat,QSettings::UserScope,NT_STORAGE,"Panel").fileName()
                                       :settingsPath,QSettings::IniFormat) {
        setObjectName("ntPanel");
        setFocusPolicy(Qt::StrongFocus);
        setWidgetResizable(true); setFrameShape(QFrame::NoFrame);
        setMinimumSize(326,180);
        role(body,"surface"); setWidget(body);
        auto *outer=new QVBoxLayout(body);
        outer->setContentsMargins(16,14,16,14);
        outer->setSpacing(14);
        for(auto *group:{layout,extras}) {
            group->setContentsMargins(0,0,0,0);
            group->setSpacing(12);
        }
        role(power,"power"); role(state,"state"); power->setCheckable(true);
        state->setToolTip("Noisy Typing " NT_UI_VERSION);
        role(help,"help"); help->setCheckable(true);
        row({state,power,help},0,outer);
        role(answers,"answers");
        answers->setWordWrap(true);
        answers->hide();
        outer->addWidget(answers);
        outer->addWidget(controls);
        outer->addStretch();
        connect(help,&QPushButton::toggled,this,[this](bool open) {
            help->setText(open?"도움말 닫기":"도움말");
            power->setVisible(!open);
            controls->setVisible(!open);
            answers->setVisible(open);
            confirmUntil=0;
        });
        role(more,"more"); more->setCheckable(true);
        role(advanced,"advanced"); advanced->hide();
        connect(more,&QPushButton::toggled,this,[this](bool open) {
            more->setText(open?"고급 설정  ▴":"고급 설정  ▾");
            advanced->setVisible(open);
            scope->clear();
            if(!open) ensureWidgetVisible(state,0,16);
            if(open) QTimer::singleShot(0,this,[this] {
                if(scope->isVisible()) ensureWidgetVisible(scope,0,16);
            });
        });
        sources->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        sources->setMinimumContentsLength(8);
        sources->setPlaceholderText("연결된 마이크 없음");
        sources->setAccessibleName("마이크 선택"); role(sources,"sources");
        layout->addWidget(sources); sources->hide();
        extras->addWidget(scope);
        role(count,"dim");
        count->setToolTip("타건 감지 횟수와 추가음 예약 횟수입니다. 예약 횟수는 실제 재생 횟수와 다를 수 있습니다.");
        environment->setToolTip("최근 뚜렷한 타건의 피크 추정값과 보정 기준의 차이입니다. 6 dB 이상 변하면 표시합니다. 마이크 위치를 직접 측정하지 않습니다.");
        row({count,environment},0,extras);
        progress->setRange(0,10000); progress->setTextVisible(false); progress->setFixedHeight(5);
        layout->addWidget(progress);
        role(guide,"dim"); guide->setWordWrap(true);
        guide->setMinimumHeight(guide->fontMetrics().lineSpacing()*2);
        layout->addWidget(guide);
        role(start,"start");
        start->setToolTip("보정에 성공하면 짧은 타건음이 이 PC에 ‘이전 샘플’로 자동 저장돼요.");
        layout->addWidget(start);
        for(auto &k:knobs) {
            auto *name=new QLabel(k.name);
            k.value->setFixedWidth(46); role(k.value,"value");
            k.value->setAlignment(Qt::AlignRight|Qt::AlignVCenter);
            k.slider->setObjectName(k.key); k.slider->setAccessibleName(k.name);
            k.slider->setRange(k.lo,k.hi);
            if(&k==&knobs[0]) {
                name->setFixedWidth(82);
                row({name,k.slider,k.value},1);
            } else {
                const bool sensitivity=&k==&knobs[2];
                QString tip=QString::fromUtf8(sensitivity?sensitivityTip:repeatTip);
                auto *line=new QHBoxLayout;
                line->setSpacing(6);
                line->addWidget(name);
                name->setToolTip(tip);
                k.slider->setToolTip(tip);
                k.slider->setAccessibleDescription(tip);
                auto *question=new QLabel("?");
                role(question,sensitivity?"senseHelp":"densityHelp");
                question->setAlignment(Qt::AlignCenter);
                question->setFixedSize(18,18);
                question->setCursor(Qt::WhatsThisCursor);
                question->setToolTip(tip);
                question->setAccessibleName(QString::fromUtf8(k.name)+" 도움말");
                question->setAccessibleDescription(tip);
                line->addWidget(question);
                line->addStretch();
                line->addWidget(k.value);
                auto *section=new QVBoxLayout;
                section->setSpacing(2);
                section->addLayout(line);
                section->addWidget(k.slider);
                extras->addLayout(section);
            }
            connect(k.slider,&QSlider::valueChanged,this,[this]{apply();});
        }
        role(helper,"dim"); role(hint,"hint");
        helper->setToolTip(keyboardTip);
        hint->setToolTip(keyboardTip);
        row({hint,helper},0,extras);
        auto *divider=new QFrame; role(divider,"divider"); divider->setFixedHeight(1);
        layout->addWidget(divider);
        layout->addWidget(more);
        layout->addWidget(advanced);
        for(int i=0;i<previousSlot;++i) {
            auto name=presets.value(slotPath(i)+"name",QString("프리셋 %1").arg(i+1)).toString();
            slot->addItem(name=="이전 샘플" ? name+" (설정)" : name);
        }
        slot->addItem("이전 샘플");
        slot->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        slot->setMinimumContentsLength(6);
        slot->setAccessibleName("설정 프리셋"); role(slot,"slot");
        role(save,"save"); role(load,"load"); role(notice,"dim");
        role(renamePreset,"renamePreset"); role(presetName,"presetName");
        role(acceptName,"acceptName"); role(cancelName,"cancelName");
        presetName->setMaxLength(40);
        presetName->setAccessibleName("프리셋 이름");
        presetName->setPlaceholderText("프리셋 이름");
        auto *names=new QHBoxLayout;
        names->setSpacing(7);
        names->addWidget(slot,1); names->addWidget(renamePreset);
        names->addWidget(presetName,1); names->addWidget(acceptName); names->addWidget(cancelName);
        extras->addLayout(names);
        auto *actions=new QHBoxLayout;
        actions->addWidget(save,1); actions->addWidget(load,1);
        extras->addLayout(actions);
        editName(false);
        notice->setWordWrap(true);
        extras->addWidget(notice);
        setStyleSheet(R"(
            #ntPanel, #surface { background:#1a212e; border:0; }
            #ntPanel QScrollBar:vertical {background:#1a212e; width:10px; margin:3px 1px;}
            #ntPanel QScrollBar::handle:vertical {background:#53647a; min-height:32px; border-radius:4px;}
            #ntPanel QScrollBar::handle:vertical:hover {background:#8396ae;}
            #ntPanel QScrollBar::add-line:vertical, #ntPanel QScrollBar::sub-line:vertical {height:0px;}
            #ntPanel QScrollBar::add-page:vertical, #ntPanel QScrollBar::sub-page:vertical {background:transparent;}
            #surface * { color:#e6ecf6; font: 13px "Malgun Gothic"; }
            #surface QLabel { background:transparent; padding:0; border:0; }
            #surface QLabel#answers {font-size:13px; color:#d4e0ef; padding:4px 0;}
            #surface QLabel#state {font-size:16px; font-weight:bold;}
            #surface QLabel#dim {font-size:12px; color:#aab9cd;}
            #surface QLabel#value {font:600 13px "Segoe UI"; color:#78e4cd;}
            #surface QLabel#senseHelp, #surface QLabel#densityHelp {
                border:1px solid #869ab5; border-radius:9px; color:#c9d9ef; font:700 12px "Segoe UI";
            }
            #surface QLabel#senseHelp:hover, #surface QLabel#densityHelp:hover {
                color:#102925; background:#60e3c1; border-color:#60e3c1;
            }
            #surface QLineEdit#presetName {background:#10151f; color:#e6ecf6; border:1px solid #60e3c1; border-radius:7px; padding:6px 8px; min-height:18px;}
            #surface QPushButton, #surface QComboBox {background:#2a3547; border:1px solid #39475e; border-radius:7px; padding:6px 10px; min-height:18px;}
            #surface QComboBox QAbstractItemView {background:#253145; selection-background-color:#435572; color:white;}
            #surface QPushButton:hover,#surface QComboBox:hover {background:#354559;}
            #surface QPushButton#help {color:#9cebd9; border-color:#34534f; background:#223a3d;}
            #surface QPushButton#more {color:#c2cfe1; text-align:left; background:transparent; border:0; padding:5px 0;}
            #surface QPushButton#more:hover,#surface QPushButton#help:hover {color:white; background:#304354;}
            #surface QPushButton#power {font-weight:bold; min-width:36px; background:#60e3c1; color:#102925; border-color:#60e3c1;}
            #surface QPushButton#power:checked {background:#2a3547; color:#e6ecf6; border-color:#39475e;}
            #surface QPushButton#start {background:#28453f; color:#8bf3d6; border-color:#336355; font-weight:bold;}
            #surface QPushButton#start:hover {background:#35564f;}
            #surface QPushButton:pressed {border-color:#88efd4;}
            #surface QPushButton:disabled, #surface QPushButton#power:disabled {background:#242c3a; border-color:#303b4f; color:#899bb3;}
            #surface QCheckBox:disabled {color:#8493a9;}
            #surface QCheckBox {spacing:6px; background:transparent;}
            #surface QSlider {min-height:21px; background:transparent;}
            #surface QSlider::groove:horizontal {height:5px; background:#39465d; border-radius:2px;}
            #surface QSlider::sub-page:horizontal {background:#56cbb3; border-radius:2px;}
            #surface QSlider::handle:horizontal {background:#e1fff7; width:13px; margin:-4px 0; border-radius:6px;}
            #surface QProgressBar {background:#354153; border:0; border-radius:2px;}
            #surface QProgressBar::chunk {background:#60e3c1;}
            #surface #divider {background:#354153;}
        )");
        // A click must not arm a second activation when the user starts typing.
        // Keep explicit Tab navigation and never install a global key handler.
        for(auto *button:body->findChildren<QAbstractButton*>()) {
            if(auto *push=qobject_cast<QPushButton*>(button)) push->setAutoDefault(false);
            connect(button,&QAbstractButton::clicked,this,[this]{setFocus(Qt::OtherFocusReason);});
        }
        for(auto *combo:{sources,slot})
            connect(combo,&QComboBox::activated,this,[this]{setFocus(Qt::OtherFocusReason);});
        for(auto &k:knobs)
            connect(k.slider,&QSlider::sliderReleased,this,[this]{setFocus(Qt::OtherFocusReason);});
        connect(sources,&QComboBox::currentIndexChanged,this,[this](int i){select(i);});
        connect(power,&QPushButton::clicked,this,[this](bool on){mode(on?nt::live:nt::bypass);});
        connect(start,&QPushButton::clicked,this,[this]{
            auto src=current();
            auto *f=src?static_cast<Filter*>(obs_obj_get_data(src.get())):nullptr;
            if(!f) return;
            if(f->mode==nt::typing && f->capturing) mode(nt::bypass);
            else if(f->mode!=nt::typing && f->mode!=nt::live && f->mode!=nt::bypass) mode(nt::live);
            else mode(nt::typing);
        });
        connect(hint,&QCheckBox::clicked,this,[this]{apply();});
        connect(renamePreset,&QPushButton::clicked,this,[this]{noticeUntil=0;editName(true);});
        connect(cancelName,&QPushButton::clicked,this,[this]{noticeUntil=0;editName(false);});
        connect(presetName,&QLineEdit::textChanged,this,[this](const QString &s){acceptName->setEnabled(!s.trimmed().isEmpty());});
        connect(presetName,&QLineEdit::returnPressed,this,[this]{commitName();});
        connect(acceptName,&QPushButton::clicked,this,[this]{commitName();});
        connect(save,&QPushButton::clicked,this,[this]{preset(true);});
        connect(load,&QPushButton::clicked,this,[this]{preset(false);});
        connect(slot,&QComboBox::currentIndexChanged,this,[this]{deleteUntil=noticeUntil=0;refresh(false);});
        connect(&clock,&QTimer::timeout,this,[this]{tick();});
        refresh(false);
    }
    QSize sizeHint() const override {return {378,302};}
    void choose(Filter *f) {scan(f);}
    void tick() {
        if(ticks++%20==0) scan();
        refresh(true);
    }
    void showEvent(QShowEvent *e) override {
        QScrollArea::showEvent(e);
        scope->clear(); tick(); clock.start(50);
    }
    void hideEvent(QHideEvent *e) override {
        clock.stop(); ticks=0; confirmUntil=0;
        QScrollArea::hideEvent(e);
    }
};

QPointer<Panel> panel;
#ifdef NT_FREECSHOT
// The host may not expose OBS docks. Create a normal Qt tool window only
// when requested by the user, on the UI thread, owned by the filter dialog.
bool panelAvailable() {
    return qobject_cast<QApplication*>(QCoreApplication::instance())!=nullptr;
}
void registerPanel() {}
void unregisterPanel() { delete panel.data(); }
void openPanel(Filter *f) {
    if(!panelAvailable()) return;
    if(!panel) {
        panel=new Panel;
        panel->setParent(QApplication::activeModalWidget(),Qt::Window);
        panel->setAttribute(Qt::WA_QuitOnClose,false);
        panel->setAttribute(Qt::WA_DeleteOnClose);
        panel->setWindowTitle("NoisyTyping · 프릭샷 플러스");
        panel->resize(420,620);
    }
#else
bool panelAvailable() {return !panel.isNull();}
void openPanel(Filter *f) {
#endif
    if(!panel) return;
    panel->choose(f);
    auto *dock=qobject_cast<QDockWidget*>(panel->parentWidget());
    QWidget *target=dock?static_cast<QWidget*>(dock):panel.data();
    target->show();
    target->raise();
    target->activateWindow();
}
#ifndef NT_FREECSHOT
constexpr auto dockId="NoisyTyping.Monitor";
void registerPanel() {
    if(!qobject_cast<QApplication*>(QCoreApplication::instance())) return;
    auto frontend=GetModuleHandleW(L"obs-frontend-api.dll");
    if(!frontend) return;
    using AddDock=bool (*)(const char*,const char*,void*);
    auto add=reinterpret_cast<AddDock>(GetProcAddress(frontend,"obs_frontend_add_dock_by_id"));
    if(!add) return;
    auto *widget=new Panel;
    if(add(dockId,"NoisyTyping",widget)) panel=widget;
    else delete widget;
}
void unregisterPanel() {
    if(!panel) return;
    if(auto frontend=GetModuleHandleW(L"obs-frontend-api.dll")) {
        using RemoveDock=void (*)(const char*);
        auto remove=reinterpret_cast<RemoveDock>(GetProcAddress(frontend,"obs_frontend_remove_dock"));
        if(remove) remove(dockId);
    }
}

#endif
