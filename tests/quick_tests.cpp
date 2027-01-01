#include <QTest>
#include <QSignalSpy>
#include <QtEndian>
#include "ui/clip_feedback.h"
#include <QTcpServer>
#include <QTcpSocket>
#include <QSemaphore>
#include <atomic>
#include "media/audio_tempo.h"
#include "media/clip_reader.h"
#include <cmath>
#include "quick/studio.h"
#include "platform/game_detection.h"
#include "core/game_identity.h"
#include "core/replay_buffer.h"
#include "quick/markup.h"
#include "quick/capture_thumbnail.h"
#ifdef Q_OS_WIN
#include "platform/windows_audio.h"
#endif
#include <QImageReader>
#include <QCryptographicHash>
#include "core/variant.h"
#include "core/app_log.h"
#include <QQuickItem>
#include <QQmlEngine>
#include <QApplication>
#include <QTemporaryDir>
#include <QProcess>
#include <QJsonArray>
#include <QJsonDocument>
#include "quick_metrics.h"
#ifdef Q_OS_WIN
namespace clipsapp {
std::shared_ptr<CaptureBackend> createPatternBackend(const RecordingProfile&,int);
std::shared_ptr<CaptureBackend> createSyntheticCaptureBackend(const RecordingProfile&);
}
#endif
using namespace clipsapp;
using namespace clipsapp::quick;

class QuickTests final : public QObject {
    Q_OBJECT
    static bool sample(const QString& path,bool tiny=false) {
        QProcess generator;
        generator.start(QCoreApplication::applicationDirPath()+"/ffmpeg.exe",
            {"-nostdin","-loglevel","error","-f","lavfi","-i",
            tiny?"testsrc2=s=160x90:r=15:d=2":"color=c=0x203e4a:s=640x360:r=25:d=30",
            "-f","lavfi","-i",tiny?"sine=frequency=250:d=2":"sine=frequency=250:d=30",
            "-map","0:v","-map","1:a","-map","1:a","-map","1:a","-c:v","mpeg4","-g","12","-threads","2","-c:a","aac","-b:a","32k",path});
        const bool ok=generator.waitForFinished(30000) && generator.exitCode()==0 && QFileInfo::exists(path);
        if (!ok) qWarning().noquote()<<generator.errorString()<<generator.readAllStandardError();
        return ok;
    }
    static QQuickItem* visual(QQuickItem* root, const QString& id) {
        if (!root || !root->isVisible()) return nullptr;
        if (root->objectName()==id) return root;
        for (auto* child:root->childItems()) if (auto* result=visual(child,id)) return result;
        return nullptr;
    }
    static QPoint centre(QQuickItem* item) {
        return item->mapToScene(item->boundingRect().center()).toPoint();
    }
    static bool press(Studio& window, const QString& id) {
        auto* panel=visual(window.rootObject(),"padPanel");
        auto* button=visual(panel?panel:window.rootObject(),id);
        if (!button || !button->isEnabled()) return false;
        QTest::mouseClick(&window,Qt::LeftButton,Qt::NoModifier,centre(button));
        return true;
    }
    // Matched A/B runs use the same release binary, decoder and workload.
    // Only the test can restore the full-size gradient and suppress idle reclamation.
    static void memoryReference(Studio& studio) {
        if (!qEnvironmentVariableIsSet("CLIPSAPP_QA_BEFORE")) return;
        auto* background=visual(studio.rootObject(),"sceneBackdrop");
        QVERIFY(background);
        QVERIFY(background->setProperty("sourceSize",QSize(1600,1000)));
#ifdef Q_OS_WIN
        auto* timer=studio.findChild<QTimer*>("memoryRest");
        QVERIFY(timer);
        timer->blockSignals(true);
#endif
        qInfo()<<"MEMORY REFERENCE full backdrop, idle reclamation off";
    }
    static void liveObjects(Studio& studio,const QString& name) {
        qInfo().noquote()<<"LIVE"<<name<<"objects"<<studio.findChildren<QObject*>().size()
                         <<"items"<<studio.contentItem()->findChildren<QQuickItem*>().size()
                         <<"players"<<studio.findChildren<ClipPlayer*>().size();
    }
    // Diagnostic probes are restricted to the test process. Compare caches
    // independently and check the first frame after each intervention.
    static void memoryProbe(Studio& studio,const QString& name,char probe) {
        QElapsedTimer clock;
        clock.start();
        bool ok=true;
        switch (probe) {
          case 'G': studio.engine()->collectGarbage(); break;
          case 'T': studio.engine()->trimComponentCache(); break;
          case 'R': studio.releaseResources(); break;
#ifdef Q_OS_WIN
          case 'H':
          case 'C':
          case 'P': {
            // Windows 8.1+ HeapOptimizeResources. Some MinGW versions omit
            // this declaration. The system heap and CRT heap can differ.
            struct { DWORD version,flags; } info{1,0};
            const HANDLE heap=probe=='P'?GetProcessHeap():probe=='C'?reinterpret_cast<HANDLE>(_get_heap_handle()):nullptr;
            ok=HeapSetInformation(heap,static_cast<HEAP_INFORMATION_CLASS>(3),&info,sizeof(info));
            break;
          }
#endif
          case 'N': break;
          default: QFAIL("Unknown memory probe");
        }
        const auto cost=clock.nsecsElapsed();
        qInfo().noquote()<<"PROBE"<<name<<QChar::fromLatin1(probe)<<"ok"<<ok<<"cost-ms"<<cost/1.e6;
        QVERIFY(ok);
    }
    static void checkRetention(Studio& studio,int cycles) {
        if (cycles<20) return;
        // The unforced measurements come first. The last three probes isolate
        // QML garbage, definitions and scene graph caches in the test window.
        auto count=[&](const QString& name){
            liveObjects(studio,name);
            QuickMetrics::memory(name);
        };
        count("last-cycle");
        QuickMetrics::settle(11000);
        count("settled");
        if (qEnvironmentVariableIsSet("CLIPSAPP_QA_NATURAL")) return;
        auto timed=[&](const QString& name,auto run){
            QElapsedTimer clock; clock.start();
            run();
            qInfo().noquote()<<"COST"<<name<<clock.nsecsElapsed()/1.e6<<"ms";
            QuickMetrics::settle(1200);
            count(name);
        };
        // Separate the two allocator pools before testing QML and scene caches.
        const auto after=qgetenv("CLIPSAPP_QA_RECLAIM");
        for (int i=0;i<after.size();++i) {
            const auto tag=QStringLiteral("probe-%1-%2").arg(i).arg(QChar::fromLatin1(after[i]));
            memoryProbe(studio,tag,after[i]);
            QuickMetrics::settle(550); count(tag);
        }
        timed("garbage",[&]{ studio.engine()->collectGarbage(); });
        timed("definitions",[&]{ studio.engine()->trimComponentCache(); });
        timed("resources",[&]{ studio.releaseResources(); });
    }
    // Opt-in allocation probe. Exercise the real pooled packet store at a
    // fixed 55 Mbit/s without contending for the user's active GPU encoder.
    // These are sized bytes, not a second media capture or an encode test.
    static void bufferMemory() {
        constexpr int fps=60, audioRate=48000;
        constexpr qint64 second=1000000, videoBytes=55000000/8;
        ReplayBuffer window(60*second,2048LL*1024*1024);
        VideoPages pages;
        const QByteArray video(1024*1024,'V');
        ReplaySnapshot held;
        auto measure=[&](const QString& name){
            qInfo().noquote()<<"WINDOW"<<name<<"seconds"<<window.seconds()<<"bytes"<<window.bytes()
                             <<"snapshot-packets"<<held.packets.size();
            QuickMetrics::memory(name);
        };
        qint64 audio=0;
        for (qint64 i=0;i<240*fps;++i) {
            EncodedPacket frame;
            frame.ptsUs=frame.dtsUs=i*second/fps;
            const auto next=(i+1)*second/fps;
            frame.durationUs=next-frame.ptsUs;
            frame.keyframe=!(i%(2*fps));
            // An IDR uses eight shares of a 2 s GOP, the other frames one.
            const auto within=i%(2*fps);
            const auto unit=[&](qint64 n){return (2*videoBytes*n)/(2*fps+7);};
            const auto bytes=frame.keyframe?unit(8):unit(within+8)-unit(within+7);
            QVERIFY(bytes>0 && bytes<=video.size());
            pages.store(frame,video.constData(),int(bytes));
            window.push(std::move(frame));
            while (audio*second/audioRate<next) {
                for (int track=1;track<=3;++track) {
                    EncodedPacket packet;
                    packet.stream=track;
                    packet.ptsUs=packet.dtsUs=audio*second/audioRate;
                    packet.durationUs=(audio+1024)*second/audioRate-packet.dtsUs;
                    packet.data=QByteArray(512,'A'); // 192 kbit/s per track
                    window.push(std::move(packet));
                }
                audio+=1024;
            }
            if ((i+1)%fps) continue;
            const auto elapsed=(i+1)/fps;
            if (elapsed==30 || elapsed==60 || elapsed==120 || elapsed==180 || elapsed==240) {
                QCOMPARE(window.seconds(),double(std::min<qint64>(60,elapsed)));
                measure("packets-"+QString::number(elapsed));
            }
            if (elapsed==120) {
                held=window.snapshot();
                QCOMPARE(held.seconds(),60.);
                measure("pinned");
            }
            if (elapsed==126) {
                QCOMPARE(held.packets.first().payload().size(),unit(8));
                measure("pinned-6s");
                held={};
                measure("unpin");
            }
        }
        window.clear(); pages.clear();
        QCOMPARE(window.bytes(),0);
        QuickMetrics::settle(2100);
        measure("buffer-released");
    }
    static void healthy(Studio& studio) {
        const auto issues=studio.smokeReport().value("qmlWarnings").toArray();
        QVERIFY2(issues.isEmpty(),QJsonDocument(issues).toJson().constData());
    }
private slots:
    void visibleShutdown() {
        const auto logs=qEnvironmentVariable("CLIPSAPP_TEST_HISTORY");
        if (!logs.isEmpty()) {
            QVERIFY(QDir(logs).exists() && QDir(logs).isEmpty());
            installAppLog(logs);
        }
        QTemporaryDir directory; QVERIFY(directory.isValid());
        const auto store=directory.filePath("studio");
        auto config=AppConfig::defaults();
        config.libraryPath=directory.filePath("media");
        QString error; QVERIFY(ConfigStore(store).save(config,error));
        const auto path=config.libraryPath+"/pause.mp4";
        QVERIFY(QDir().mkpath(config.libraryPath)); QVERIFY(sample(path,true));
        for (int i=0;i<3;++i) {
            bool hidden=false,late=false;
            QPointer<Playback> player;
            {
                Studio studio(store,true);
                QCOMPARE(studio.performance().value("history").toBool(),!logs.isEmpty());
                QVERIFY(studio.initialize());
                studio.show();
                QTRY_COMPARE_WITH_TIMEOUT(studio.clips().count(),1,5000);
                if (i==1) {
                    studio.clips().select(path);
                    QTRY_VERIFY_WITH_TIMEOUT(studio.player().ready(),5000);
                    QVERIFY(!studio.player().playing());
                }
                if (i==2) {
                    studio.hide();
                    studio.show();
                    QTRY_VERIFY(studio.isVisible());
                }
                player=&studio.player();
                connect(&studio,&QWindow::visibilityChanged,this,[&](QWindow::Visibility v) {
                    if (v!=QWindow::Hidden) return;
                    hidden=true;
                    late=player.isNull();
                });
                healthy(studio);
                // Let the owner destroy the visible window, just as main() does.
            }
            QVERIFY(player.isNull());
            QVERIFY(hidden);
            QVERIFY2(!late,"Window hidden after Studio's playback object was destroyed");
        }
    }
    void shutdownWithHistory() {
        // The performance journal is process-wide. Run the same shutdown test
        // in a child with private logs and an isolated source, then verify the
        // worker committed its final record before Qt finished each window.
        QTemporaryDir directory; QVERIFY(directory.isValid());
        QProcess child;
        auto env=QProcessEnvironment::systemEnvironment();
        env.insert("CLIPSAPP_TEST_HISTORY",directory.path());
        child.setProcessEnvironment(env);
        child.setProcessChannelMode(QProcess::MergedChannels);
        child.start(QCoreApplication::applicationFilePath(),{"visibleShutdown","-o","-,txt"});
        QVERIFY2(child.waitForStarted(5000),qPrintable(child.errorString()));
        QVERIFY2(child.waitForFinished(45000),qPrintable(child.errorString()));
        const auto output=child.readAll();
        QVERIFY2(child.exitStatus()==QProcess::NormalExit && child.exitCode()==0,output.constData());
        QDir logs(directory.filePath("performance"));
        int starts=0,stops=0,changes=0;
        bool open=false;
        for (const auto& entry:logs.entryInfoList({"perf-*.jsonl"},QDir::Files,QDir::Name)) {
            QFile file(entry.filePath()); QVERIFY(file.open(QIODevice::ReadOnly));
            while (!file.atEnd()) {
                const auto data=QJsonDocument::fromJson(file.readLine());
                QVERIFY(data.isObject());
                const auto event=data.object()["event"].toString();
                if (event=="app_start") { QVERIFY(!open); ++starts; open=true; }
                QVERIFY(open);
                if (event=="window_change") ++changes;
                if (event=="app_stop") { ++stops; open=false; }
            }
        }
        QCOMPARE(starts,3); QCOMPARE(stops,3);
        QVERIFY(changes>=2); QVERIFY(!open);
    }
    void steamButtons() {
        // Check the physical reports independently of USB/BLE availability.
        QByteArray usb(54,'\0');
        usb[0]=0x42;
        QCOMPARE(Gamepad::steamMask(usb),0);
        const int toBit[]={12,13,14,15,22,7,4,26,28,9,1,3,2,0,5,6,21,25,27,8,-1,-1,24,17,-1,-1,23,16};
        for (int i=0;i<int(std::size(toBit));++i) {
            usb[2+i/8]=char(1<<(i%8));
            QCOMPARE(Gamepad::steamMask(usb),toBit[i]<0 ? 0 : 1<<toBit[i]);
            usb[2+i/8]=0;
        }
        QCOMPARE(Gamepad::steamMask(QByteArrayView(usb).first(53)),-1);
        auto shortReport=usb.left(46);
        shortReport[0]=0x45; shortReport[3]=1; shortReport[4]=2;
        QCOMPARE(Gamepad::steamMask(shortReport),(1<<25)|(1<<28));
        QCOMPARE(Gamepad::describe(Gamepad::steamMask(shortReport)),QString("L4 + R5"));
        QCOMPARE(Gamepad::steamMask(QByteArrayView(shortReport).first(45)),-1);
        shortReport[0]=0x41;
        QCOMPARE(Gamepad::steamMask(shortReport),-1);
        auto config=AppConfig::defaults();
        config.replayButtons=(1<<25)|(1<<28);
        config.screenshotButtons=1<<27;
        QVERIFY(config.validationErrors().isEmpty());
        config.screenshotButtons=1<<25;
        QVERIFY(!config.validationErrors().isEmpty());
        config.screenshotButtons=(1<<21)|(1<<19);
        QVERIFY(!config.validationErrors().isEmpty());
    }
    void controllerProfiles() {
        constexpr int view=1<<5,grips=(1<<27)|(1<<28);
        auto legacy=AppConfig::defaults();
        legacy.replayButtons=view; legacy.screenshotButtons=grips;
        auto json=legacy.toJson();
        QVERIFY(!json.contains("padBindings"));
        AppConfig config; QString error;
        QVERIFY2(AppConfig::fromJson(json,config,error),qPrintable(error));
        QCOMPARE(config.padButtons("steam:receiver").replay,view);
        QCOMPARE(config.padButtons("steam:receiver").screenshot,grips);
        QCOMPARE(config.padButtons("ps:first").replay,0);
        QCOMPARE(config.padButtons("xbox:1").screenshot,0);
        config.screenshotButtons=0x1000;
        QCOMPARE(config.padButtons("ds4").replay,view); // generic legacy buttons remain available
        config.padBindings.insert("ds4",{});
        QCOMPARE(config.padButtons("ds4").replay,0); // explicit clear wins over legacy
        config.replayButtons=config.screenshotButtons=0;
        config.padBindings.insert("ps",{0x100,0x200});
        config.preferredPad="ps";
        QVERIFY(config.attachPad("ps:first"));
        QVERIFY(!config.attachPad("ps:second"));
        QCOMPARE(config.preferredPad,QString("ps:first"));
        QCOMPARE(config.padButtons("ps:first").screenshot,0x200);
        QCOMPARE(config.padButtons("ps:second").screenshot,0);
        config.padBindings.insert("steam:receiver",{view,grips});
        config.padBindings.insert("ps:second",{0x200,0x100}); // same model, reversed actions
        config.padBindings.insert("xbox:1",{0x300,view});
        config.preferredPad="steam:receiver";
        AppConfig restored;
        QVERIFY2(AppConfig::fromJson(config.toJson(),restored,error),qPrintable(error));
        QVERIFY(restored.padBindings==config.padBindings);
        QCOMPARE(restored.preferredPad,config.preferredPad);
        QCOMPARE(restored.padButtons("xbox:2").replay,0);
        for (const auto& pair:QList<PadButtons>{{grips,0},{1<<18,0},{0x300,0x100},{3,0},{0,12}}) {
            config.padBindings["xbox:1"]=pair;
            QVERIFY(!config.validationErrors().isEmpty());
        }
        config=restored;
        config.padBindings["ds4"]={1<<20,0};
        QVERIFY(!config.validationErrors().isEmpty());

        Gamepad pad(nullptr);
        QSignalSpy shots(&pad,&Gamepad::screenshotRequested),replays(&pad,&Gamepad::saveRequested);
        pad.setBindings(restored,true,true);
        const auto feed=[&](int slot,int mask,const QString& id) {
            QVERIFY(QMetaObject::invokeMethod(&pad,"receiveDevice",Qt::DirectConnection,
                Q_ARG(int,slot),Q_ARG(int,mask),Q_ARG(unsigned,1u),Q_ARG(QString,id)));
        };
        feed(8,0,"steam:receiver"); feed(8,view,"steam:receiver"); feed(8,0,"steam:receiver");
        QCOMPARE(replays.count(),1); QCOMPARE(shots.count(),0);
        feed(4,0,"ps:first"); QCOMPARE(pad.activeId(),QString("ps:first"));
        feed(4,view,"ps:first"); feed(4,0,"ps:first");
        QCOMPARE(replays.count(),1); QCOMPARE(shots.count(),0);
        feed(5,0,"ps:second"); feed(4,0x100,"ps:first");
        QCOMPARE(pad.activeId(),QString("ps:first")); QCOMPARE(replays.count(),2);
        feed(5,0x100,"ps:second"); feed(4,0,"ps:first");
        QCOMPARE(pad.activeId(),QString("ps:second")); QCOMPARE(shots.count(),1);
        feed(8,grips,"steam:receiver"); feed(8,grips,"steam:receiver");
        QCOMPARE(shots.count(),2);
        feed(4,-1,"ps:first"); feed(5,0x100,"ps:first"); // replacement already holding a key
        QCOMPARE(replays.count(),2);
        feed(5,0,"ps:first"); feed(5,0x100,"ps:first"); feed(5,0,"ps:first");
        QCOMPARE(replays.count(),3);
        pad.setBindings(restored,false,true);
        feed(5,0x100,"ps:first"); feed(5,0,"ps:first"); feed(5,0x200,"ps:first");
        QCOMPARE(replays.count(),3); QCOMPARE(shots.count(),3);
    }
    void audioTempo() {
        for (double speed : {.5,1.5,2.}) {
            AudioTempo tempo(speed);
            float block[1920]={};
            int total=0;
            double power=0;
            const auto collect=[&] {
                for (;;) {
                    const int count=tempo.read(block,480);
                    if (count<=0) return count;
                    total+=count;
                    for (int i=0;i<2*count;++i) power+=block[i]*block[i];
                }
            };
            for (int start=0;start<48000;start+=960) {
                for (int i=0;i<960;++i) block[2*i]=block[2*i+1]=.5f*std::sin((i+start)*.057595865f);
                tempo.push(block,960);
                QCOMPARE(collect(),0);
            }
            tempo.push(nullptr,0);
            QCOMPARE(collect(),-1);
            QVERIFY(total>0 && power/total>.12);
            QVERIFY(std::abs(total-48000/speed)<2000);
        }
    }
    void render() {
        QTest::failOnWarning(QRegularExpression("DelegateModel::.*"));
        QTemporaryDir directory; QVERIFY(directory.isValid());
        const auto root=directory.filePath("Clips"); const auto configPath=directory.filePath("config"); ConfigStore store(configPath);
        auto config=AppConfig::defaults(); config.replayButtons=192; config.screenshotButtons=256; config.libraryPath=root; QString error; QVERIFY2(store.save(config,error),qPrintable(error));
        QStringList paths;
        const QStringList names={"Clutch 1v3","Arrêt décisif","Défuse au buzzer","Dépassement final","Ace en défense","But en ciseau","Remontée finale"};
        const QStringList games={"Nova Strike","Turbo Ball","Nova Strike","Skyline Rally","Nova Strike","Turbo Ball","Turbo Ball"};
        // Optional media for reviewing the same seven clips as the design study.
        const bool demo=qEnvironmentVariableIntValue("CLIPSAPP_STUDIO_DEMO")==1;
        const bool variants=demo && qEnvironmentVariableIsSet("CLIPSAPP_QA_EXTRA");
        if (demo) {
            // Match the source and track ordering from Panorama 05 without
            // changing the user's profile, opening a device or recording audio.
            auto* p=config.activeProfile();
            config.compressLevel=2;
            auto& video=p->video;
            video.targetId="synthetic"; video.targetLabel="Écran principal · 2560 × 1440";
            video.width=2560; video.height=1440; video.fps=60;
            video.encoder="nvenc"; video.preset="high"; video.captureCursor=true;
            applyQualityPreset(video);
            p->replay.memoryLimitMiB=1024;
            p->sources.swapItemsAt(0,1); p->tracks.swapItemsAt(0,1);
            p->sources[2].targetId="C:/Fixtures/Discord.exe";
            p->sources[2].targetLabel="Discord.exe"; p->sources[2].enabled=true;
            config.defaultMix[mixKey("Jeu")]=.9;
            config.defaultMix[mixKey("Micro")]=1.3;
            config.defaultMix[mixKey("Discord")]=.72;
            QVERIFY2(store.save(config,error),qPrintable(error));
        }
        const auto generated=directory.filePath("fixture.media");
        const auto fallback=directory.filePath("source.mp4");
        if (!demo) {
            QVERIFY(sample(fallback));
            QVERIFY(QFile::rename(fallback,generated));
        }
        const QTime times[]={{21,42},{20,15},{19,3},{17,48},{23,10},{22,31},{21,5}};
        for(int i=0;i<names.size();++i){
            QVERIFY(QDir(root).mkpath(games[i]));
            const auto path=root+"/"+games[i]+"/"+names[i]+".mp4"; paths.append(path);
            const auto source=i==4 && demo && QFileInfo::exists(QCoreApplication::applicationDirPath()+"/fixtures/editor.mp4")?
                QCoreApplication::applicationDirPath()+"/fixtures/editor.mp4":demo ? QCoreApplication::applicationDirPath()+"/fixtures/"+QString::number(i)+".mp4" : QString();
            // The compact slide-show fixtures are already smaller than an AV1
            // transcode. Give the three inputs in this scenario the frequent
            // keyframes of an editing source, without touching the fixtures.
            if (demo && qEnvironmentVariableIsSet("CLIPSAPP_QA_PACK") && (i==0 || i==4 || i==6)) {
                QProcess prepare;
                prepare.start(QCoreApplication::applicationDirPath()+"/ffmpeg.exe",
                    {"-nostdin","-loglevel","error","-i",source,"-map","0:v:0","-map","0:a?",
                     "-c:v","mpeg4","-q:v","3","-g","5","-threads","3","-c:a","copy",path});
                QVERIFY2(prepare.waitForFinished(45000) && prepare.exitCode()==0,prepare.readAllStandardError().constData());
            } else QVERIFY(QFile::copy(demo?source:generated,path));
            QFile file(path); QVERIFY(file.open(QIODevice::ReadWrite));
            const auto day=demo && qEnvironmentVariableIsSet("CLIPSAPP_QA_MONTH")
                ? QDate(QDate::currentDate().year()-1,12,26).addDays(-i*3)
                : QDate::currentDate().addDays(i<4?0:-1);
            QVERIFY(file.setFileTime(QDateTime(day,times[i]),QFileDevice::FileModificationTime));
        }
        const int stills[]={4,2,5,1,0,3};
        for (int i=0;i<6;++i) {
            const int j=stills[i];
            const auto images=screenshotsDirectory(config.libraryPath)+"/"+games.at(j);
            QVERIFY(QDir().mkpath(images));
            QImage photo(960,540,QImage::Format_RGB32); photo.fill(QColor::fromHsv(i*40,158,177));
            const auto still=QCoreApplication::applicationDirPath()+"/fixtures/"+QString::number(j)+".jpg";
            if (demo && QFileInfo::exists(still)) photo.load(still);
            const auto name=images+"/"+(i==0?"Porte du temple":names.at(j))+".png";
            QVERIFY(photo.save(name));
            QFile file(name); QVERIFY(file.open(QIODevice::ReadWrite));
            QVERIFY(file.setFileTime(QDateTime(QDate::currentDate().addDays(-1),times[4]).addSecs(-i*3600),QFileDevice::FileModificationTime));
        }
        LibraryLabels labels(QDir(configPath).filePath("library-tags.json"));
        QVERIFY(labels.setFavorites({paths[0],paths[4],paths[5]},true,error));
        if (demo) {
            Index snapshot(configPath);
            snapshot.marks[paths[0]][18000]="Dernier duel";
            snapshot.marks[paths[6]][22000]="Égalisation";
            QVERIFY(snapshot.saveMarks());
        }
        Studio studio(configPath,true);
        if (demo && qEnvironmentVariableIsSet("CLIPSAPP_QA_CLICK")) {
            studio.setFlag(Qt::WindowTransparentForInput);
            studio.setPosition(studio.screen()->availableGeometry().topLeft()-QPoint(studio.width()-2,studio.height()-2));
        }
        QVERIFY(studio.initialize());
        studio.show();
        QTRY_COMPARE_WITH_TIMEOUT(studio.clips().count(),7,5000);
        auto* scene=studio.rootObject()->findChild<QQuickItem*>("scene"); QVERIFY(scene);
        const auto output=QDir(QCoreApplication::applicationDirPath()).filePath(demo ? "ui-previews" : "ui-previews/tests");
        QDir().mkpath(output);
        const auto inspect=qEnvironmentVariable("CLIPSAPP_QA_LAYOUT").split(',',Qt::SkipEmptyParts);
        auto snap=[&](const QString& name){
            if (demo && inspect.size()>0) {
                QTest::qWait(inspect.contains(name)?475:45);
                if (inspect.contains(name)) {
                    const auto page=scene->property("page").toInt();
                    for (const auto& size: {QSize(980,650),QSize(1280,720),QSize(1440,900),QSize(1920,1080),QSize(2560,1440)}) {
                        studio.resize(size);
                        QTest::qWait(290);
                        QVERIFY(studio.grabWindow().save(output+"/size-"+QString::number(size.width())+"-"+name+".png"));
                        QCOMPARE(scene->property("page").toInt(),page);
                        QVERIFY(scene->width()>=1449);
                        QVERIFY(scene->height()>=926);
                    }
                    studio.resize(1600,1000); QTest::qWait(291);
                }
                return;
            }
            if (qEnvironmentVariableIsSet("CLIPSAPP_QA_EDITOR") && !name.startsWith("ed")) { QTest::qWait(70); return; }
            QTest::qWait(demo && qEnvironmentVariableIsSet("CLIPSAPP_QA_SHORT") && name!="night" && name!="violet" && name!="welcome" && name!="journal"?60:480);
            if (demo && qEnvironmentVariableIsSet("CLIPSAPP_QA_SHORT") && name!="welcome" && name!="journal" && name!="night" && name!="violet") return;
            const auto shot=studio.grabWindow();
            QVERIFY(!shot.isNull());
            QVERIFY(shot.save(output+"/qml-"+name+".png"));
        };
        if (demo) QTest::qWait(1000);
        studio.clips().select(paths[4]);
        {
            QTRY_VERIFY_WITH_TIMEOUT(studio.player().ready(),4000);
            studio.player().range(12000,24000); studio.player().seek(18000);
        }
        if (demo && qEnvironmentVariableIsSet("CLIPSAPP_QA_MONTH")) {
            snap("months"); healthy(studio); return;
        }
        snap("grid");
        if (demo && qEnvironmentVariableIsSet("CLIPSAPP_QA_CLICK")) {
            for (const auto& pair : {qMakePair(QString("nav-3"),QString("railFreeze")),
                                     qMakePair(QString("settings-1"),QString("sectionFreeze")),
                                     qMakePair(QString("nav-0"),QString("railFreeze"))}) {
                auto* freeze=scene->findChild<QQuickItem*>(pair.second); QVERIFY(freeze);
                auto* nav=visual(scene,pair.first); QVERIFY(nav);
                const auto point=centre(nav);
                QTest::mousePress(&studio,Qt::LeftButton,Qt::NoModifier,point);
                studio.grabWindow(); QTest::qWait(53); studio.grabWindow();
                if (!studio.software()) QVERIFY(freeze->property("frozen").toBool());
                QTest::mouseRelease(&studio,Qt::LeftButton,Qt::NoModifier,point);
                if (!studio.software()) QVERIFY(freeze->property("fading").toBool());
                std::vector<QImage> frames;
                for (int timeout : {0,20,45,85,330}) {
                    if (timeout) QTest::qWait(timeout);
                    frames.push_back(studio.grabWindow());
                }
                for (int i=0;i<int(frames.size());++i)
                    QVERIFY(frames.at(i).save(output+"/qml-flow-"+pair.first+"-"+QString::number(i)+".png"));
                QVERIFY(!freeze->property("active").toBool());
            }
            studio.clips().select(paths[4]);
            QTRY_VERIFY_WITH_TIMEOUT(studio.player().ready(),4000);
            QTest::qWait(320);
            QVERIFY(QMetaObject::invokeMethod(scene,"libraryAction",Q_ARG(QVariant,QVariant("open"))));
            auto* ed=visual(scene,"editor"); QVERIFY(ed);
            QVERIFY(ed->property("fromLibrary").toBool());
            std::vector<QImage> moments;
            for (int timeout : {0,20,45,95,355}) {
                if (timeout) QTest::qWait(timeout);
                moments.push_back(studio.grabWindow());
            }
            QCOMPARE(ed->property("lift").toDouble(),1.);
            QCOMPARE(ed->property("reveal").toDouble(),1.);
            QVERIFY(visual(ed,"editor-timeline"));
            for (int i=0;i<int(moments.size());++i)
                QVERIFY(moments.at(i).save(output+"/qml-flow-editor-"+QString::number(i)+".png"));
            healthy(studio); return;
        }
        if (demo && qEnvironmentVariableIsSet("CLIPSAPP_QA_GRID")) { healthy(studio); return; }
        if (inspect.isEmpty() && !qEnvironmentVariableIsSet("CLIPSAPP_QA_SHORT") && !qEnvironmentVariableIsSet("CLIPSAPP_QA_EDITOR")) {
            QSignalSpy scrubs(&studio,&Studio::skimmed);
            auto* review=scene->findChild<QQuickItem*>("preview");
            QVERIFY(review);
            const auto time=studio.player().position();
            QTest::mouseMove(&studio,review->mapToScene({review->width()*.73,review->height()*.25}).toPoint());
            QTRY_VERIFY_WITH_TIMEOUT(scrubs.size()>0,3000);
            QVERIFY(!studio.player().playing());
            QCOMPARE(studio.player().position(),time);
            snap("hover");
            QCOMPARE(scrubs.size(),1);
            QTest::mouseMove(&studio,QPoint(450,296));
            QTRY_VERIFY_WITH_TIMEOUT(scrubs.size()>=2,3000);
            snap("hover-grid");
            QTest::mouseMove(&studio,QPoint(725,18));
        }
        if (variants && inspect.isEmpty()) {
            auto* replay=visual(scene,"replay");
            auto* save=visual(scene,"save-clip");
            auto* record=visual(scene,"record");
            auto* trash=visual(scene,"reviewTrash");
            QVERIFY(replay && save && record && trash);
            const auto hover=[&](QPoint pos, const QString& title, const QString& shot) {
                QTest::mouseMove(&studio,pos);
                QTRY_VERIFY_WITH_TIMEOUT(visual(scene,"hint"),1600);
                auto* hint=visual(scene,"hint"); QVERIFY(hint);
                QTRY_COMPARE_WITH_TIMEOUT(hint->property("spec").toMap()["title"].toString(),title,1600);
                QCOMPARE(hint->property("above").toBool(),shot=="tip-trash");
                snap(shot);
                QTest::mouseMove(&studio,{801,31});
                QTRY_VERIFY_WITH_TIMEOUT(!visual(scene,"hint"),1000);
            };
            hover(centre(save),"Sauvegarde indisponible","disabled");
            auto active=studio.capture();
            active["active"]=true; active["elapsed"]="01:00"; active["capacity"]="01:00"; active["canSave"]=true;
            replay->setProperty("stateData",active);
            QTest::qWait(1020);
            hover(centre(save),"Sauvegarder le clip","tip-save");
            hover(centre(replay)-QPoint(28,0),"Arrêter le replay","tip-replay");
            hover(centre(trash),"Mettre à la corbeille","tip-trash");
            emit studio.replaySaved();
            snap("saved");
            active["recording"]=true; active["recordClock"]="00:48"; record->setProperty("stateData",active);
            QTest::qWait(1000);
            snap("recording");
            replay->setProperty("stateData",studio.capture()); record->setProperty("stateData",studio.capture());
            studio.preferences()->preset(1); snap("violet-grid");
            studio.preferences()->preset(2); snap("night-grid");
            studio.revertConfig();
        }
        studio.clips().select(paths[1],true);
        snap("batch");
        studio.clips().select(paths[1],true);
        QCOMPARE(studio.clips().single()->path(),paths[4]);
        QCOMPARE(studio.player().path(),paths[4]);
        studio.clips().setGrid(false);
        snap("list");
        auto* const selected=studio.clips().single();
        studio.clips().select(paths[2],true);
        studio.clips().select(paths[1],true);
        snap("batch-list");
        studio.clips().select(paths[1],true);
        studio.clips().select(paths[2],true);
        QCOMPARE(studio.clips().single(),selected);
        auto action=[&](QString command) {
            return QMetaObject::invokeMethod(scene,"libraryAction",Q_ARG(QVariant,QVariant(command)));
        };
        QVERIFY(action("classify"));
        snap("classify");
        QVERIFY(QMetaObject::invokeMethod(scene,"closeSheet"));
        QVERIFY(action("permanent")); QCOMPARE(studio.pendingTrash(),1);
        studio.undoTrash();
        QVERIFY(QFile::exists(paths[4]));
        if (studio.player().ready()) {
            const auto time=studio.player().position();
            studio.player().toggle();
            QTRY_VERIFY_WITH_TIMEOUT(studio.player().position()>time+150,3000);
            studio.player().pause();
        }
        if (demo && inspect.isEmpty() && !qEnvironmentVariableIsSet("CLIPSAPP_QA_SHORT"))
            QTRY_VERIFY_WITH_TIMEOUT(!visual(scene,"notice"),4800);
        QVERIFY(QMetaObject::invokeMethod(scene,"viewMedia",Q_ARG(QVariant,QVariant(false))));
        QVERIFY(visual(scene,"viewer")); snap("viewer");
        auto* speaker=visual(scene,"viewerSpeaker"); QVERIFY(speaker);
        auto* sound=visual(scene,"viewerVolume"); QVERIFY(sound);
        auto* level=visual(scene,"viewerLevel"); QVERIFY(level);
        QTest::mouseMove(&studio,centre(speaker));
        QTRY_VERIFY_WITH_TIMEOUT(sound->opacity()>.99,700);
        QTest::mouseMove(&studio,centre(level));
        QTest::qWait(295);
        QVERIFY(sound->isEnabled());
        const int beforeVolume=studio.player().volume();
        QTest::mouseClick(&studio,Qt::LeftButton,Qt::NoModifier,centre(level));
        QVERIFY(qAbs(studio.player().volume()-50)<=1);
        studio.player().setVolume(beforeVolume);
        QTest::mouseMove(&studio,QPoint(591,301));
        QTRY_VERIFY_WITH_TIMEOUT(sound->opacity()<.01,900);
        QVERIFY(QMetaObject::invokeMethod(scene,"exitMedia"));
        QVERIFY(!studio.player().playing());
        QVERIFY(action("open"));
        QTRY_COMPARE_WITH_TIMEOUT(scene->property("page").toInt(),3,1200);
        auto* editor=scene->findChild<QQuickItem*>("editor");
        QVERIFY(editor);
        auto& deck=studio.player();
        if (deck.ready()) {
            deck.range(12000,24000); deck.seek(18000);
            deck.mark(14000,"Arrivée"); deck.mark(18000,"Action principale"); deck.mark(22000,"Sortie");
            if (demo) QTest::qWait(400);
        }
        snap("ed");
        scene->setProperty("detail",5);
        snap("ed-notes");
        QVERIFY(scene->findChild<QQuickItem*>("bookmarks"));
        scene->setProperty("detail",0);
        QVERIFY(QMetaObject::invokeMethod(editor,"send",Q_ARG(QVariant,QVariant(false))));
        QVERIFY(scene->property("modal").toBool());
        snap("ed-export");
        QVERIFY(QMetaObject::invokeMethod(scene,"closeSheet"));
        if (deck.ready() && qEnvironmentVariableIsSet("CLIPSAPP_QA_MEDIA")) {
            auto& work=studio.operations();
            const auto temp=directory.filePath("exports"); QVERIFY(QDir().mkpath(temp));
            const auto panel=[&](){return QMetaObject::invokeMethod(scene,"openSheet",Q_ARG(QVariant,QVariant("JobPanel")),Q_ARG(QVariant,QVariant(QVariantMap{})));};
            const auto closeResult=[&] { return QMetaObject::invokeMethod(scene,"closeSheet"); };
            QVERIFY(work.exportFile(temp,"Extrait",0,0,1,true));
            QVERIFY(panel()); snap("ed-progress");
            QTRY_VERIFY_WITH_TIMEOUT(!work.running(),60000);
            snap("ed-ready"); QVERIFY(closeResult());
            QVERIFY2(work.result(0)["ok"].toBool(),qPrintable(work.result(0)["detail"].toString()));
            QVERIFY(QFileInfo::exists(temp+"/Extrait.mp4")); work.finish();
            QVERIFY(work.share({deck.path()},20000000,"h264",true,true));
            QVERIFY(panel());
            QTRY_VERIFY_WITH_TIMEOUT(!work.running(),60000);
            QTest::qWait(410);
            snap("ed-shared"); QVERIFY(closeResult());
            QVERIFY2(work.result(0)["ok"].toBool(),qPrintable(work.result(0)["detail"].toString()));
            const auto output=work.result(0)["target"].toString();
            QVERIFY(QFileInfo::exists(output)); QVERIFY(QFileInfo(output).size()<=20000000);
            QCOMPARE(QFileInfo(output).fileName(),names[4]+".discord.mp4");
            QCOMPARE(work.result(0)["duration"].toLongLong(),12000);
            QCOMPARE(work.result(0)["codec"].toString(),QString("H.264"));
            {
                ClipReader outputReader(output,false,true);
                QVERIFY(std::abs(outputReader.info().durationMs-work.result(0)["duration"].toLongLong())<110);
                QCOMPARE(outputReader.info().videoCodec.toLower(),QString("h264"));
                QCOMPARE(QFileInfo(output).size(),work.result(0)["size"].toLongLong());
            }
            work.finish(); QVERIFY(!QFileInfo::exists(output));
        }
        editor->setProperty("tab",1); snap("ed-sound");
        editor->setProperty("tab",2);
        if (deck.ready()) {
            const auto size=deck.source().size;
            const int side=int(.8*size.height())&~1;
            deck.setCrop((size.width()-side)/2,(size.height()-side)/2,side,side);
        }
        snap("ed-crop");
        editor->setProperty("largeCrop",true); snap("ed-large"); editor->setProperty("largeCrop",false);
        editor->setProperty("tab",3); snap("ed-marks");
        editor->setProperty("tab",4); snap("ed-info");
        editor->setProperty("tab",0);
        if (deck.ready()) { deck.setOmit(true); QCOMPARE(deck.length(),deck.duration()-12000); }
        snap("ed-omit");
        if (deck.ready()) {
            deck.commitCut(); deck.setOmit(true); deck.range(1200,1800); deck.commitCut();
            QCOMPARE(deck.edit().cuts.size(),2);
            QCOMPARE(deck.length(),deck.duration()-12600);
            QVERIFY(validateEdit(deck.source(),deck.edit()).isEmpty());
            deck.removeCut(0); QCOMPARE(deck.edit().cuts.size(),1);
            deck.undo(); QCOMPARE(deck.edit().cuts.size(),2);
            deck.redo(); QCOMPARE(deck.edit().cuts.size(),1);
            deck.reset();
        }
        if (deck.ready()) { deck.range(12000,24000); deck.seek(18000); }
        QVERIFY(QMetaObject::invokeMethod(editor,"send",Q_ARG(QVariant,QVariant(true))));
        QTRY_VERIFY_WITH_TIMEOUT(visual(scene,"share-panel"),1200);
        QCOMPARE(scene->property("page").toInt(),3);
        snap("ed-share");
        QVERIFY(press(studio,"share-discord"));
        QCOMPARE(scene->property("page").toInt(),11);
        snap("ed-discord");
        scene->setProperty("sharePaths",QStringList{paths[4],paths[6],paths[0]});
        snap("ed-multishare");
        QCOMPARE(scene->findChild<QQuickItem*>("discord")->property("bytes").toLongLong(),QFileInfo(paths[4]).size()+QFileInfo(paths[6]).size()+QFileInfo(paths[0]).size());
        scene->setProperty("page",0);
        studio.clips().choose({paths[0],paths[6],paths[4]});
        scene->setProperty("page",5);
        snap("ed-compress");
        if (demo && qEnvironmentVariableIsSet("CLIPSAPP_QA_PACK")) {
            auto& work=studio.operations();
            const QStringList batch{paths[0],paths[6],paths[4]};
            auto* compressor=visual(scene,"compressor"); QVERIFY(compressor);
            QVERIFY(compressor->setProperty("engine",1));
            const auto original=[&](QString path) {
                QFile input(path);
                if (!input.open(QFile::ReadOnly)) return QByteArray{};
                return QCryptographicHash::hash(input.readAll(),QCryptographicHash::Sha256);
            };
            QList<QByteArray> before;
            for (const auto& path : batch) { before.append(original(path)); QVERIFY(!before.last().isEmpty()); }
            QVERIFY(press(studio,"compressSelection"));
            QTRY_VERIFY_WITH_TIMEOUT(work.running(),1500);
            snap("ed-packing");
            QTRY_VERIFY_WITH_TIMEOUT(!work.running(),120000);
            auto* report=visual(scene,"compression-result"); QVERIFY(report);
            QTRY_COMPARE_WITH_TIMEOUT(report->property("gain").toDouble(),1.,1800);
            snap("ed-packed");
            QCOMPARE(work.rowCount(),3);
            for (int i=0;i<batch.size();++i) {
                const auto result=work.result(i);
                const auto path=batch[i];
                QCOMPARE(result["source"].toString(),path);
                QCOMPARE(original(path),before[i]);
                QVERIFY2(result["ok"].toBool(),qPrintable(result["detail"].toString()));
                const auto saved=result["target"].toString();
                QVERIFY(saved!=path && QFileInfo::exists(saved));
                QCOMPARE(QFileInfo(saved).size(),result["size"].toLongLong());
                QVERIFY(QFileInfo(saved).size()<QFileInfo(path).size());
                ClipReader output(saved,false,true);
                QCOMPARE(output.info().videoCodec.toLower(),QString("av1"));
                QCOMPARE(output.info().audio.size(),i==2?3:0);
            }
            work.finish();
        }
        if (qEnvironmentVariableIsSet("CLIPSAPP_QA_EDITOR")) { healthy(studio); return; }
        scene->setProperty("page",2);
        QTRY_COMPARE_WITH_TIMEOUT(studio.shots().count(),6,3000);
        snap("gallery");
        studio.shots().setGrid(false); snap("images");
        scene->setProperty("page",4);
        if (demo) {
            auto* controls=visual(scene,"annotation"); QVERIFY(controls);
            auto* layer=qobject_cast<PenLayer*>(visual(scene,"annotations")); QVERIFY(layer);
            QTRY_VERIFY_WITH_TIMEOUT(!layer->original().isEmpty() && layer->width()>1,3000);
            QTest::qWait(400);
            const auto draw=[&](int tool,QPointF from,QPointF to) {
                controls->setProperty("tool",tool);
                const auto point=[&](QPointF p){return layer->mapToScene({p.x()*layer->width(),p.y()*layer->height()}).toPoint();};
                QTest::mousePress(&studio,Qt::LeftButton,Qt::NoModifier,point(from));
                QTest::mouseMove(&studio,point(to),25);
                QTest::mouseRelease(&studio,Qt::LeftButton,Qt::NoModifier,point(to));
            };
            draw(2,{.428,.39},{.584,.665});
            draw(1,{.69,.303},{.602,.406});
            QVERIFY(layer->canUndo());
            snap("annotation");
            layer->undo(); QVERIFY(layer->changedImage());
            layer->undo(); QVERIFY(!layer->changedImage());
        } else snap("annotation");
        scene->setProperty("viewingPhotos",true);
        scene->setProperty("fullscreen",true);
        snap("photo-full");
        scene->setProperty("fullscreen",false);
        scene->setProperty("page",6);
        if (demo) {
            // Isolated Studio cannot open the desktop. Feed one frame through
            // the same provider as the live source. Leaving the page must
            // drop it again, including its access URL.
            auto* prefs=studio.preferences();
            QTest::qWait(300);
            QTRY_VERIFY_WITH_TIMEOUT(!prefs->discovering(),4000);
            QVERIFY(prefs->screenImage().isEmpty());
            auto* art=dynamic_cast<Art*>(studio.engine()->imageProvider("art"));
            QVERIFY(art);
            const QImage frame(":/temple.jpg");
            QVERIFY(!frame.isNull());
            art->badges["monitor"]=frame.scaled(640,360,Qt::KeepAspectRatioByExpanding,Qt::SmoothTransformation);
            emit prefs->screenChanged();
            QVERIFY(!prefs->screenImage().isEmpty());
        }
        snap("capture");
        auto sheet=[&](const QString& name,const QVariantMap& args={}){
            return QMetaObject::invokeMethod(scene,"openSheet",Q_ARG(QVariant,QVariant(name)),Q_ARG(QVariant,QVariant(args)));
        };
        auto close=[&]{return QMetaObject::invokeMethod(scene,"closeSheet");};
        QVERIFY(sheet("VideoPanel")); snap("advanced"); QVERIFY(close());
        QVERIFY(sheet("GamesPanel")); snap("games"); QVERIFY(close());
        scene->setProperty("detail",4); snap("system");
        QVERIFY(studio.preferences()->screenImage().isEmpty());
        scene->setProperty("detail",1); snap("audio");
        if (variants) {
            QVERIFY(press(studio,"routeSource1")); snap("assignment");
            QVERIFY(press(studio,"option2"));
            snap("third-track");
        }
        studio.preferences()->route(1,0); snap("shared");
        QCOMPARE(scene->property("page").toInt(),6);
        studio.preferences()->route(1,1);
        QVERIFY(sheet("SourcePanel",{{"target","C:/Fixtures/Discord.exe"},{"targetName","Discord.exe"},
            {"laneId",studio.profileData()["tracks"].toList().at(2).toMap()["id"]},{"gain",72}}));
        snap("source"); QVERIFY(close());
        QVERIFY(sheet("SourcePanel",{{"row",demo?0:1}})); snap("source-mix"); QVERIFY(close());
        QVERIFY(sheet("MixPanel")); snap("mix"); QVERIFY(close());
        scene->setProperty("detail",2); snap("keys");
        for (auto model:QStringList{"ps","ds4","xbox","steam"}) {
            const auto draft=model=="ps"?0x300:model=="ds4"?0x2001:model=="xbox"?0x1088:0x12020100;
            QVERIFY(sheet("PadPanel",{{"chosen",model},{"shot",true},{"buttons",draft}}));
            snap("pad-"+model); QVERIFY(close());
        }
        QVERIFY(sheet("KeyPanel",{{"label","Poser un signet"},{"action",2}})); snap("key"); QVERIFY(close());
        scene->setProperty("detail",3); snap("style");
        QVERIFY(sheet("ColorPanel",{{"title","Accent"},{"original",QColor("#69e1bc")},{"channel","accent"}})); snap("color"); QVERIFY(close());
        studio.preferences()->keepTheme(1,"Studio");
        QTest::mouseClick(&studio, Qt::LeftButton, Qt::NoModifier, QPoint(692,376));
        for (int i=0;i<4;i++) {
            QTest::qWait(104);
            if (demo && inspect.isEmpty()) studio.grabWindow().save(output+"/qml-changing"+QString::number(i)+".png");
        }
        snap("violet");
        QTRY_COMPARE_WITH_TIMEOUT(studio.palette()["style"].toInt(),1,1500);
        QTest::mouseClick(&studio, Qt::LeftButton, Qt::NoModifier, QPoint(911,376));
        QTest::qWait(350); snap("night");
        QTRY_COMPARE_WITH_TIMEOUT(studio.palette()["style"].toInt(),2,1500);
        if (variants) {
            auto* p=studio.preferences();
            p->preset(0); p->keepTheme(0,"Lagon");
            QVERIFY(p->importTheme("CLIPS1-2-080F1E-FFAF90-EFF6FF-FFD581-0B172A"));
            p->keepTheme(1,"Éclipse");
            snap("personal");
        }
        studio.revertConfig();
        scene->setProperty("page",20); snap("diagnostic");
        scene->setProperty("page",26); snap("journal");
        auto* journal=visual(scene,"journal"); QVERIFY(journal);
        QCOMPARE(studio.versions().value(0),QString("1.0.0"));
        QCOMPARE(studio.versions().value(1),QString("0.8.5"));
        QCOMPARE(journal->property("section").toInt(),0);
        QVERIFY(journal->property("highlights").toBool());
        const auto news=studio.release(0).value("groups").toList().first().toMap().value("rows").toList();
        QVERIFY(news.size()>=10);
        for (const auto& entry:news) QVERIFY(!entry.toMap()["head"].toString().isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(journal->property("pages").toInt()>=2,1500);
        const auto firstEnd=journal->property("endRow").toInt();
        QVERIFY(firstEnd>=3 && firstEnd<=5);
        QVERIFY(press(studio,"nextNotes"));
        QCOMPARE(journal->property("startRow").toInt(),firstEnd);
        QVERIFY(press(studio,"previousNotes"));
        QCOMPARE(journal->property("startRow").toInt(),0);
        QVERIFY(press(studio,"section-2"));
        QTRY_VERIFY_WITH_TIMEOUT(journal->property("fixes").toBool(),800);
        snap("corrections");
        QVERIFY(press(studio,"release-0.8.5"));
        QTRY_VERIFY_WITH_TIMEOUT(journal->property("endRow").toInt()>firstEnd,1500);
        snap("history");
        QVERIFY(press(studio,"activeRelease"));
        QCOMPARE(journal->property("part").toInt(),0);
        scene->setProperty("page",13); snap("welcome");
        healthy(studio);
    }
    void libraryNavigation() {
        QTemporaryDir directory; QVERIFY(directory.isValid());
        const auto root=directory.path(); const auto configPath=directory.filePath("config"); ConfigStore store(configPath);
        auto config=AppConfig::defaults(); config.clipsView="grid"; config.libraryPath=directory.filePath("library"); QString error;
        QVERIFY(QDir().mkpath(config.libraryPath)); QVERIFY(store.save(config,error));
        const auto media=directory.filePath("tiny.mp4");
        QVERIFY(sample(media,true));
        Studio studio(configPath,true);
        QVERIFY(studio.initialize());
        studio.show();
        auto* const scene=studio.rootObject()->findChild<QQuickItem*>("scene"); QVERIFY(scene);
        QTRY_VERIFY_WITH_TIMEOUT(studio.clips().loaded(),3000);
        QTRY_VERIFY_WITH_TIMEOUT(scene->findChild<QQuickItem*>("first-clip"),2000);
        const auto output=QDir(QCoreApplication::applicationDirPath()).filePath("ui-previews");
        QDir().mkpath(output);
        QTest::qWait(280);
        QVERIFY(studio.grabWindow().save(output+"/qml-empty.png"));
        auto& shelf=studio.clips();
        const auto start=QDateTime(QDate::currentDate().addDays(-1),QTime(23,30));
        for (int i=0;i<192;++i) {
            const auto path=config.libraryPath+QString("/Partie %1.mp4").arg(i,3,10,QLatin1Char('0'));
            QVERIFY(QFile::copy(media,path));
            QFile file(path); QVERIFY(file.open(QIODevice::ReadWrite));
            QVERIFY(file.setFileTime(start.addSecs(-i),QFileDevice::FileModificationTime));
        }
        studio.refresh();
        QTRY_COMPARE_WITH_TIMEOUT(shelf.count(),192,5000);
        auto findRows=[&](){return scene->findChild<QQuickItem*>("clip-rows");};
        auto* rows=findRows(); QVERIFY(rows);
        QTest::qWait(550);
        // A date can be chosen from the count badge or the sort menu, even with no matches.
        QVERIFY(press(studio,"dateBadge")); QTest::qWait(190);
        QVERIFY(studio.grabWindow().save(output+"/qml-date.png"));
        QVERIFY(scene->property("menuOpen").toBool());
        QVERIFY(press(studio,"option1"));
        QTRY_COMPARE_WITH_TIMEOUT(shelf.count(),0,800);
        QVERIFY(press(studio,"sortClips")); QTest::qWait(190); studio.grabWindow();
        QVERIFY(press(studio,"option5")); QTest::qWait(190); studio.grabWindow();
        QVERIFY(press(studio,"option0"));
        QTRY_COMPARE_WITH_TIMEOUT(shelf.count(),192,800);
        QTest::qWait(200);
        rows->setProperty("contentY",rows->property("originY").toReal()+4100.);
        QTest::qWait(170);
        const auto saved=shelf.scrollTarget();
        QVERIFY(saved.x()>=10);
        auto* target=shelf.at((int(saved.x())+1)*shelf.columns()); QVERIFY(target);
        QSignalSpy changes(&shelf,&Shelf::arranged);
        studio.favorite({target->path()},true);
        QCOMPARE(changes.size(),0);
        QCOMPARE(shelf.scrollTarget(),saved);
        QTest::mouseClick(&studio,Qt::LeftButton,Qt::NoModifier,QPoint(502,400));
        QTRY_VERIFY_WITH_TIMEOUT(shelf.single(),1100);
        const auto picked=shelf.single()->path();
        auto* bar=scene->findChild<QQuickItem*>("review"); QVERIFY(bar);
        QTRY_VERIFY_WITH_TIMEOUT(bar->opacity()>.99,1200);
        QTest::mouseClick(&studio,Qt::LeftButton,Qt::ControlModifier,QPoint(780,400));
        QTRY_COMPARE_WITH_TIMEOUT(shelf.selection().size(),2,1200);
        auto* batch=scene->findChild<QQuickItem*>("batch"); QVERIFY(batch);
        QTRY_VERIFY_WITH_TIMEOUT(batch->opacity()>.99,1200);
        QTest::qWait(206);
        QSignalSpy transfer(&studio,&Studio::fileDragStarted);
        const auto drag=[&](QPoint start){
            QTest::mousePress(&studio,Qt::LeftButton,Qt::NoModifier,start);
            QTest::mouseMove(&studio,start+QPoint(49,4),33);
            QTest::mouseRelease(&studio,Qt::LeftButton,Qt::NoModifier,start+QPoint(56,4));
        };
        auto* area=visual(scene,"dragBatch"); QVERIFY(area);
        const auto selection=shelf.selection();
        drag(area->mapToScene({59,38}).toPoint());
        QCOMPARE(transfer.size(),1);
        QCOMPARE(transfer.takeFirst().first().value<QList<QUrl>>().size(),2);
        drag(QPoint(502,400));
        QCOMPARE(transfer.size(),1);
        QCOMPARE(transfer.takeFirst().first().value<QList<QUrl>>().size(),2);
        QCOMPARE(shelf.selection(),selection);
        QTest::mouseClick(&studio,Qt::LeftButton,Qt::ControlModifier,QPoint(780,400));
        QTRY_VERIFY_WITH_TIMEOUT(shelf.single(),1200);
        QCOMPARE(shelf.single()->path(),picked);
        QTRY_VERIFY_WITH_TIMEOUT(bar->opacity()>.99 && !batch->isVisible(),1200);
        QTest::qWait(460);
        const auto before=shelf.scrollTarget();
        QTest::mouseDClick(&studio,Qt::LeftButton,Qt::NoModifier,QPoint(502,400));
        QTRY_COMPARE_WITH_TIMEOUT(scene->property("page").toInt(),3,1200);
        QTRY_VERIFY_WITH_TIMEOUT(studio.player().ready(),4000);
        studio.player().mark(425,"Premier arrêt");
        studio.player().mark(425);
        auto& deck=studio.player();
        const auto label=[&]{ return deck.marks().value(0).toMap()["label"].toString(); };
        QCOMPARE(label(),QString("Premier arrêt"));
        deck.label(425,"Premier arrêt · ouverture");
        QCOMPARE(label(),QString("Premier arrêt · ouverture"));
        deck.removeMark(425);
        QVERIFY(deck.marks().isEmpty());
        QTest::qWait(450);
        QVERIFY(press(studio,"editorUndo"));
        QCOMPARE(label(),QString("Premier arrêt · ouverture"));
        QVERIFY(press(studio,"editorUndo"));
        QCOMPARE(label(),QString("Premier arrêt"));
        QVERIFY(press(studio,"editorUndo"));
        QVERIFY(deck.marks().isEmpty());
        QVERIFY(press(studio,"editorRedo"));
        QCOMPARE(label(),QString("Premier arrêt"));
        QVERIFY(press(studio,"editorRedo"));
        QCOMPARE(label(),QString("Premier arrêt · ouverture"));
        deck.undo();
        deck.settle();
        deck.range(180,720);
        QVERIFY(!deck.editing()["redo"].toBool());
        deck.undo();
        QCOMPARE(label(),QString("Premier arrêt"));
        scene->setProperty("detail",0);
        QCOMPARE(studio.player().marks().first().toMap().value("label").toString(),QString("Premier arrêt"));
        QTest::qWait(180);
        scene->setProperty("page",0);
        QTest::qWait(550);
        rows=findRows(); QVERIFY(rows);
        QVERIFY(before.x()>=10);
        QVERIFY(rows->property("contentY").toReal()>rows->property("originY").toReal()+2000);
        QCOMPARE(shelf.scrollTarget().x(),before.x());
        shelf.setQuery("premier arret");
        QCOMPARE(shelf.count(),1);
        QCOMPARE(shelf.single()->path(),picked);
        QTRY_VERIFY_WITH_TIMEOUT(studio.player().ready(),3000);
        // The library shows a seek-only timeline with the real file size.
        QVERIFY(!visual(scene,"cutTimes"));
        auto* range=visual(scene,"review-range"); QVERIFY(range && !range->property("trimmable").toBool());
        QCOMPARE(visual(scene,"reviewSize")->property("text").toString(),shelf.single()->details()["size"].toString());
        scene->setProperty("page",3);
        QTRY_VERIFY_WITH_TIMEOUT(visual(scene,"markIn") && visual(scene,"markOut"),2000);
        QVERIFY(QMetaObject::invokeMethod(scene,"openSheet",Q_ARG(QVariant,QVariant("CutPanel")),Q_ARG(QVariant,QVariant(QVariantMap{}))));
        QTest::qWait(307);
        auto* cut=visual(scene,"quickCut"); QVERIFY(cut);
        auto* startField=visual(scene,"cutBegin"); auto* endField=visual(scene,"cutEnd");
        QVERIFY(startField && endField);
        startField->setProperty("text","0,225"); endField->setProperty("text","00:00,230");
        QVERIFY(!cut->property("valid").toBool());
        endField->setProperty("text","00:01,407");
        QVERIFY(cut->property("valid").toBool());
        QCOMPARE(cut->property("pin").toMap()["time"].toInt(),425);
        QVERIFY(studio.grabWindow().save(output+"/qml-quick-cut.png"));
        QVERIFY(press(studio,"cutApply"));
        QCOMPARE(studio.player().begin(),225); QCOMPARE(studio.player().end(),1407);
        scene->setProperty("page",0);
        // Share handles only exist in the dedicated Discord preparation view.
        deck.shareRange(300,600);
        QCOMPARE(deck.begin(),225); QCOMPARE(deck.end(),1407);
        QTest::qWait(300);
        auto* split=visual(scene,"resizeReview"); QVERIFY(split);
        const auto point=centre(split);
        QTest::mousePress(&studio,Qt::LeftButton,Qt::NoModifier,point);
        QTest::mouseMove(&studio,point-QPoint(0,82),38);
        QTest::mouseRelease(&studio,Qt::LeftButton,Qt::NoModifier,point-QPoint(0,82));
        QVERIFY(scene->property("reviewHeight").toReal()>330);
        QVERIFY(studio.grabWindow().save(output+"/qml-review-large.png"));
        // The small preview must still fill the available width, both after
        // dragging only the splitter and after resizing the whole window.
        const auto raised=centre(split);
        QTest::mousePress(&studio,Qt::LeftButton,Qt::NoModifier,raised);
        QTest::mouseMove(&studio,raised+QPoint(0,171),38);
        QTest::mouseRelease(&studio,Qt::LeftButton,Qt::NoModifier,raised+QPoint(0,171));
        QCOMPARE(scene->property("reviewHeight").toInt(),215);
        const auto originalSize=studio.size();
        for (const auto& size:{originalSize,QSize(980,650),QSize(1379,829),originalSize}) {
            studio.resize(size); QTest::qWait(60);
            auto* review=visual(scene,"review"); QVERIFY(review);
            auto* controls=visual(review,"review-controls"); QVERIFY(controls);
            auto* timeline=visual(review,"review-range"); QVERIFY(timeline);
            const auto corner=controls->mapToItem(review,QPointF(controls->width(),controls->height()));
            QVERIFY(qAbs(review->width()-corner.x()-38)<.1);
            QVERIFY(corner.y()<=review->height()+.1);
            const auto end=timeline->mapToItem(review,QPointF(timeline->width(),0));
            QVERIFY(review->width()-end.x()<55);
            QVERIFY(studio.grabWindow().save(output+"/qml-review-small-"+QString::number(size.width())+".png"));
        }
        QTest::mouseDClick(&studio,Qt::LeftButton,Qt::NoModifier,centre(split));
        QCOMPARE(scene->property("reviewHeight").toInt(),273);
        scene->setProperty("collapsed",true); QTest::qWait(250);
        QVERIFY(!studio.player().playing());
        QVERIFY(studio.grabWindow().save(output+"/qml-review-mini.png"));
        QVERIFY(press(studio,"showReview"));
        QCOMPARE(scene->property("collapsed").toBool(),false);
        shelf.setQuery({});
        shelf.setGrid(false);
        QTest::qWait(250);
        QTest::mouseDClick(&studio,Qt::LeftButton,Qt::NoModifier,QPoint(531,320));
        QTRY_COMPARE_WITH_TIMEOUT(scene->property("page").toInt(),3,1200);
        studio.announceUpdated("0.8.5");
        QTRY_COMPARE_WITH_TIMEOUT(scene->property("page").toInt(),26,1200);
        QTest::qWait(250);
        for (const int which:{0,1,2}) {
            if (which) {
                // Return to the journal after the previous card.
                scene->setProperty("page",26);
                QTest::qWait(70);
            }
            QVERIFY(press(studio,"news-"+QString::number(which)));
            QTRY_COMPARE_WITH_TIMEOUT(scene->property("page").toInt(),which?6:3,1200);
            if (!which) {
                auto* ed=visual(scene,"editor"); QVERIFY(ed);
                QVERIFY(ed->property("notebook").toBool());
            } else {
                QCOMPARE(scene->property("detail").toInt(),which==1?2:3);
                QVERIFY(visual(scene,"settingsContent"));
            }
        }
        healthy(studio);
    }
    void audioFormats() {
        QTemporaryDir directory; QVERIFY(directory.isValid());
        const auto store=directory.filePath("settings");
        auto config=AppConfig::defaults(); config.motion=3;
        config.libraryPath=directory.filePath("clips");
        QString error; QVERIFY(ConfigStore(store).save(config,error));
        const auto source=config.libraryPath+"/Démo.mp4";
        QVERIFY(QDir().mkpath(config.libraryPath)); QVERIFY(sample(source,true));
        QFile original(source); QVERIFY(original.open(QIODevice::ReadOnly));
        const auto before=original.readAll(); original.close();
        Studio studio(store,true); QVERIFY(studio.initialize()); studio.show();
        auto& shelf=studio.clips(); auto& deck=studio.player(); auto& work=studio.operations();
        auto* const scene=visual(studio.rootObject(),"scene"); QVERIFY(scene);
        QTRY_COMPARE_WITH_TIMEOUT(shelf.count(),1,5000);
        shelf.select(source);
        QTRY_VERIFY_WITH_TIMEOUT(deck.ready(),5000);
        QVERIFY(QMetaObject::invokeMethod(scene,"libraryAction",Q_ARG(QVariant,QVariant("open"))));
        QTRY_VERIFY_WITH_TIMEOUT(visual(scene,"markIn"),2000);
        QVERIFY(!visual(scene,"editorFormat"));
        auto* editor=visual(scene,"editor"); QVERIFY(editor);
        deck.setOmit(true); deck.range(800,1200); deck.commitCut(); deck.range(200,1800);
        QCOMPARE(deck.length(),1200);
        deck.separate(true);
        deck.setTrack(0,"muted",true);
        for (int i:{1,2}) { deck.setTrack(i,"muted",false); deck.setTrack(i,"volume",50); }
        QCOMPARE(work.plan(2,0,true)["extension"].toString(),".m4a");
        QVERIFY(work.plan(2,0,true,9).isEmpty());
        QVERIFY(!work.exportFile(config.libraryPath,"Erreur",2,0,0,true,-1));
        QVERIFY(QMetaObject::invokeMethod(editor,"send",Q_ARG(QVariant,QVariant(false))));
        QTRY_VERIFY_WITH_TIMEOUT(visual(scene,"export-kind"),1500);
        QVERIFY(QMetaObject::invokeMethod(visual(scene,"export-kind"),"picked",Q_ARG(int,2)));
        QTest::qWait(350);
        const auto output=QCoreApplication::applicationDirPath()+"/ui-previews/tests";
        const bool snapshots=qEnvironmentVariableIsSet("CLIPSAPP_QA_MEDIA");
        QVERIFY(press(studio,"export-audio-format"));
        QTRY_VERIFY_WITH_TIMEOUT(scene->property("menuOpen").toBool(),500);
        // The isolated native window is outside the desktop. Force a frame
        // so the ListView creates its delegates even when Windows occludes it.
        studio.grabWindow();
        QTRY_VERIFY_WITH_TIMEOUT(visual(scene,"option1"),1000);
        if (snapshots) {
            QVERIFY(QDir().mkpath(output));
            QVERIFY(studio.grabWindow().save(output+"/qml-editor-audio-formats.png"));
        }
        QVERIFY(press(studio,"option1"));
        QTRY_COMPARE_WITH_TIMEOUT(scene->property("audioExportFormat").toInt(),1,1000);
        QTRY_VERIFY_WITH_TIMEOUT(visual(scene,"export-audio-format"),1000);
        auto* panel=visual(scene,"local-export"); QVERIFY(panel);
        const auto ext=[&] { return panel->property("calc").toMap()["extension"].toString(); };
        QCOMPARE(ext(),".mp3");
        auto* entry=visual(panel,"export-name"); QVERIFY(entry);
        QVERIFY(QMetaObject::invokeMethod(entry,"edited",Q_ARG(QString,QString("Essai"))));
        QVERIFY(press(studio,"export-audio-format"));
        QTRY_VERIFY_WITH_TIMEOUT(scene->property("menuOpen").toBool(),500);
        studio.grabWindow();
        QTRY_VERIFY_WITH_TIMEOUT(visual(scene,"option2"),1000);
        QVERIFY(press(studio,"option2"));
        QTRY_COMPARE_WITH_TIMEOUT(ext(),".wav",1000);
        auto* formatChoice=visual(panel,"export-audio-format"); QVERIFY(formatChoice);
        QVERIFY(formatChoice->property("text").toString().startsWith("WAV"));
        QCOMPARE(entry->property("text").toString(),"Essai");
        if (snapshots) {
            QTest::qWait(160);
            QVERIFY(studio.grabWindow().save(output+"/qml-export-audio.png"));
        }
        const QStringList extensions{"m4a","mp3","wav"}, codecs{"aac","mp3","pcm_s16le"};
        for (int format:{2,1,0}) {
            if (format==2) QVERIFY(press(studio,"export-create"));
            else QVERIFY(work.exportFile(config.libraryPath,"Essai.WAV",2,0,1,true,format));
            QTRY_VERIFY_WITH_TIMEOUT(!work.running(),15000);
            const auto result=work.result(0);
            QVERIFY2(result["ok"].toBool(),qPrintable(result["detail"].toString()));
            const auto path=config.libraryPath+"/Essai."+extensions[format];
            QCOMPARE(QFileInfo(result["target"].toString()).absoluteFilePath(),path);
            if (format==2) QVERIFY(QMetaObject::invokeMethod(scene,"closeSheet"));
            work.finish();
            // Decode, including encoder padding, and check the actual streams rather than just the suffix.
            QProcess read;
            read.start(QCoreApplication::applicationDirPath()+"/ffmpeg.exe",
                       {"-nostdin","-hide_banner","-i",path,"-map","0:a:0","-f","s16le","pipe:1"});
            QVERIFY(read.waitForFinished(10000));
            const auto info=QString::fromUtf8(read.readAllStandardError()).section("Stream mapping:",0,0);
            QVERIFY2(read.exitCode()==0,qPrintable(info));
            QCOMPARE(info.count("Audio:"),1); QVERIFY(!info.contains("Video:"));
            QVERIFY2(info.contains("Audio: "+codecs[format]) && info.contains("48000 Hz, stereo"),qPrintable(info));
            if (format==1) QVERIFY2(info.contains("320 kb/s"),qPrintable(info));
            const auto pcm=read.readAllStandardOutput();
            const auto duration=pcm.size()/(48*2*2);
            QVERIFY2(qAbs(duration-deck.length())<30,qPrintable(QString::number(duration)));
            QVERIFY(pcm.count(char(0))<pcm.size()/2);
            qInfo()<<"Export"<<extensions[format]<<codecs[format]<<duration<<"ms";
            QVERIFY(!work.exportFile(config.libraryPath,"Essai",2,0,0,true,format));
        }
        for (int i:{1,2}) deck.setTrack(i,"muted",true);
        QCOMPARE(work.plan(2,0,true,1)["sound"].toInt(),0);
        QVERIFY(!work.exportFile(config.libraryPath,"Silence",2,0,0,true,1));
        QVERIFY(!QFileInfo::exists(config.libraryPath+"/Silence.mp3"));
        QVERIFY(original.open(QIODevice::ReadOnly)); QCOMPARE(original.readAll(),before);
        QCOMPARE(shelf.count(),1); healthy(studio);
    }
    // Real WindowShortcuts require a focus window. The virtual Qt display
    // provides that focus without taking it from the user's open game.
    void fullscreenResume() {
        if (QGuiApplication::platformName()!="offscreen") return;
        QTemporaryDir directory; QVERIFY(directory.isValid());
        const auto store=directory.filePath("settings");
        auto config=AppConfig::defaults(); config.motion=3;
        config.libraryPath=directory.filePath("collection");
        QString error; QVERIFY(ConfigStore(store).save(config,error));
        QVERIFY(QDir().mkpath(config.libraryPath)); QVERIFY(sample(config.libraryPath+"/Lecture.mp4"));
        Studio studio(store,true);
        studio.setFlag(Qt::WindowDoesNotAcceptFocus,false);
        QVERIFY(studio.initialize());
        studio.show(); studio.requestActivate();
        QTRY_COMPARE_WITH_TIMEOUT(QGuiApplication::focusWindow(),&studio,1800);
        auto* const scene=visual(studio.rootObject(),"scene"); QVERIFY(scene);
        auto& shelf=studio.clips(); auto& deck=studio.player();
        QTRY_COMPARE_WITH_TIMEOUT(shelf.count(),1,5000);
        shelf.select(shelf.at(0)->path());
        QTRY_VERIFY_WITH_TIMEOUT(deck.ready(),5000);
        QTest::keyClick(&studio,Qt::Key_Return);
        QTRY_COMPARE_WITH_TIMEOUT(scene->property("page").toInt(),3,1000);
        deck.range(2000,24000); deck.seek(9000);
        QVERIFY(QMetaObject::invokeMethod(scene,"viewMedia",Q_ARG(QVariant,QVariant(false))));
        QTRY_VERIFY_WITH_TIMEOUT(visual(scene,"viewer") && deck.playing(),2000);
        QTRY_VERIFY_WITH_TIMEOUT(deck.position()>9150,3000);
        QTest::keyClick(&studio,Qt::Key_Space);
        QTRY_VERIFY_WITH_TIMEOUT(!deck.playing() && !deck.seeking(),1500);
        const auto paused=deck.position();
        QVERIFY(paused>=9150);
        QVERIFY(deck.preview());
        QKeyEvent repeated(QEvent::KeyPress,Qt::Key_Space,Qt::NoModifier," ",true,2);
        QCoreApplication::sendEvent(&studio,&repeated);
        QTest::qWait(100);
        QVERIFY(!deck.playing());
        QCOMPARE(deck.position(),paused);
        QTest::keyClick(&studio,Qt::Key_Space);
        QTRY_VERIFY_WITH_TIMEOUT(deck.playing() && !deck.seeking() && deck.position()!=paused,2000);
        QVERIFY2(deck.position()>=paused,qPrintable(QString("Reprise à %1 ms après une pause à %2 ms").arg(deck.position()).arg(paused)));
        QTRY_VERIFY_WITH_TIMEOUT(deck.position()>paused+150,1500);
        QTest::keyClick(&studio,Qt::Key_K);
        QTRY_VERIFY_WITH_TIMEOUT(!deck.playing() && !deck.seeking(),1500);
        const auto again=deck.position();
        QTest::mouseClick(&studio,Qt::LeftButton,Qt::NoModifier,centre(visual(scene,"viewer")));
        QTRY_VERIFY_WITH_TIMEOUT(deck.playing() && deck.position()>again+100,1500);
        deck.seek(25700);
        QTRY_VERIFY_WITH_TIMEOUT(deck.position()>25800,2000);
        QTest::keyClick(&studio,Qt::Key_Space);
        QTRY_VERIFY_WITH_TIMEOUT(!deck.playing() && !deck.seeking(),1500);
        const auto untrimmed=deck.position();
        QTest::keyClick(&studio,Qt::Key_Space);
        QTRY_VERIFY_WITH_TIMEOUT(deck.playing() && deck.position()>untrimmed+100,1500);
        deck.pause();
        QTRY_VERIFY_WITH_TIMEOUT(!deck.seeking(),1200);
        // Let playback reach the end naturally. A seek followed immediately by
        // a pause can land either side of the trim if the worker has advanced.
        deck.seek(23600);
        QTRY_VERIFY_WITH_TIMEOUT(!deck.seeking() && deck.position()==23600,1200);
        QTest::keyClick(&studio,Qt::Key_Space);
        QVERIFY(deck.playing() && deck.preview());
        QTRY_VERIFY_WITH_TIMEOUT(!deck.playing() && deck.position()==24000,2000);
        QTest::keyClick(&studio,Qt::Key_Space);
        QTRY_VERIFY_WITH_TIMEOUT(deck.playing() && deck.position()>=2000 && deck.position()<4000,2000);
        QTest::keyClick(&studio,Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!scene->property("fullscreen").toBool(),1000);
        QVERIFY(!deck.playing() && !deck.preview());
        // The editor's explicit "Lire le résultat" always starts at the in point.
        deck.seek(10300);
        QTest::keyClick(&studio,Qt::Key_Space,Qt::ShiftModifier);
        QTRY_VERIFY_WITH_TIMEOUT(deck.playing() && deck.position()>=2000 && deck.position()<4000,2000);
        deck.pause();
        // Full-screen playback from the library should also resume in place.
        scene->setProperty("page",0);
        deck.seek(12500);
        QVERIFY(QMetaObject::invokeMethod(scene,"viewMedia",Q_ARG(QVariant,QVariant(false))));
        QTRY_VERIFY_WITH_TIMEOUT(deck.playing() && deck.position()>12600,2000);
        QTest::keyClick(&studio,Qt::Key_Space);
        QTRY_VERIFY_WITH_TIMEOUT(!deck.playing() && !deck.seeking(),1500);
        const auto libraryTime=deck.position();
        QTest::keyClick(&studio,Qt::Key_Space);
        QTRY_VERIFY_WITH_TIMEOUT(deck.playing() && deck.position()>libraryTime+100,1500);
        QTest::keyClick(&studio,Qt::Key_Escape);
        healthy(studio);
    }
    void focusedShortcuts() {
        if (QGuiApplication::platformName()!="offscreen") return;
        QTemporaryDir directory; QVERIFY(directory.isValid());
        const auto store=directory.filePath("settings");
        auto config=AppConfig::defaults(); config.motion=3;
        config.libraryPath=directory.filePath("collection");
        QString error; QVERIFY(ConfigStore(store).save(config,error));
        QVERIFY(QDir().mkpath(config.libraryPath)); QVERIFY(sample(config.libraryPath+"/Partie.mp4",true));
        Studio studio(store,true);
        studio.setFlag(Qt::WindowDoesNotAcceptFocus,false);
        QVERIFY(studio.initialize());
        studio.show(); studio.requestActivate();
        QTRY_COMPARE_WITH_TIMEOUT(QGuiApplication::focusWindow(),&studio,1800);
        auto* const scene=visual(studio.rootObject(),"scene"); QVERIFY(scene);
        auto& shelf=studio.clips(); auto& deck=studio.player();
        QTRY_COMPARE_WITH_TIMEOUT(shelf.count(),1,5000);
        shelf.select(shelf.at(0)->path());
        QTRY_VERIFY_WITH_TIMEOUT(deck.ready(),5000);
        const auto key=[&](Qt::Key key,Qt::KeyboardModifiers modifiers=Qt::NoModifier) {
            QTest::keyClick(&studio,key,modifiers);
            QCoreApplication::processEvents();
        };
        deck.mark(810,"Action");
        QTRY_VERIFY_WITH_TIMEOUT(visual(scene,"reviewMark-810"),1200);
        QVERIFY(press(studio,"reviewMark-810"));
        QCOMPARE(deck.position(),810);
        key(Qt::Key_Delete);
        QVERIFY(deck.marks().isEmpty());
        QCOMPARE(studio.pendingTrash(),0);
        key(Qt::Key_Delete,Qt::ShiftModifier);
        QCOMPARE(studio.pendingTrash(),1);
        QVERIFY(!scene->property("modal").toBool());
        key(Qt::Key_Z,Qt::ControlModifier);
        QCOMPARE(studio.pendingTrash(),0);
        QVERIFY(QFileInfo::exists(config.libraryPath+"/Partie.mp4"));
        key(Qt::Key_Return);
        QTRY_COMPARE_WITH_TIMEOUT(scene->property("page").toInt(),3,1000);
        scene->setProperty("detail",5);
        deck.mark(425,"Premier arrêt");
        deck.label(425,"Contre-attaque");
        deck.removeMark(425);
        const auto label=[&]{ return deck.marks().value(0).toMap()["label"].toString(); };
        key(Qt::Key_Z,Qt::ControlModifier);
        QCOMPARE(label(),QString("Contre-attaque"));
        key(Qt::Key_Z,Qt::ControlModifier);
        QCOMPARE(label(),QString("Premier arrêt"));
        key(Qt::Key_Z,Qt::ControlModifier);
        QVERIFY(deck.marks().isEmpty());
        key(Qt::Key_Y,Qt::ControlModifier);
        QCOMPARE(label(),QString("Premier arrêt"));
        key(Qt::Key_Z,Qt::ControlModifier|Qt::ShiftModifier);
        QCOMPARE(label(),QString("Contre-attaque"));
        deck.seek(1400);
        key(Qt::Key_B);
        auto* text=visual(scene,"markText"); QVERIFY(text);
        key(Qt::Key_A);
        QVERIFY(!text->property("text").toString().isEmpty());
        key(Qt::Key_Z,Qt::ControlModifier);
        QCOMPARE(text->property("text").toString(),QString());
        QCOMPARE(label(),QString("Contre-attaque"));
        key(Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!scene->property("modal").toBool(),500);
        key(Qt::Key_Home);
        QCOMPARE(deck.position(),0);
        key(Qt::Key_Escape);
        key(Qt::Key_Escape);
        QTRY_COMPARE_WITH_TIMEOUT(scene->property("page").toInt(),0,1000);
        key(Qt::Key_4,Qt::ControlModifier);
        QCOMPARE(scene->property("page").toInt(),6);
        key(Qt::Key_5,Qt::ControlModifier);
        QCOMPARE(scene->property("page").toInt(),26);
#ifdef Q_OS_WIN
        const auto digit=[&](int digit,Qt::KeyboardModifiers modifiers=Qt::ControlModifier) {
            const QString azerty=QStringLiteral("à&é\"'(-è_ç");
            const auto upper=azerty.at(digit).toUpper();
            for (const auto type:{QEvent::KeyPress,QEvent::KeyRelease}) {
                QKeyEvent e(type,upper.unicode(),modifiers,digit?digit+1:11,'0'+digit,0,QString(azerty.at(digit)));
                QCoreApplication::sendEvent(&studio,&e);
            }
            QCoreApplication::processEvents();
        };
        const int destinations[]={0,2,5,6,26};
        for (int i=1;i<=5;++i) {
            digit(i);
            QCOMPARE(scene->property("page").toInt(),destinations[i-1]);
        }
        digit(1,Qt::ControlModifier|Qt::AltModifier);
        QCOMPARE(scene->property("page").toInt(),26);
        digit(4);
        scene->setProperty("detail",3);
        QTRY_VERIFY_WITH_TIMEOUT(visual(scene,"theme1"),1000);
        digit(2,Qt::NoModifier);
        QTRY_COMPARE_WITH_TIMEOUT(studio.palette()["style"].toInt(),1,900);
        digit(3,Qt::NoModifier);
        QTRY_COMPARE_WITH_TIMEOUT(studio.palette()["style"].toInt(),2,900);
        const QVariantMap args{{"label","Capturer une zone"},{"action",4}};
        QVERIFY(QMetaObject::invokeMethod(scene,"openSheet",Q_ARG(QVariant,QVariant("KeyPanel")),Q_ARG(QVariant,QVariant(args))));
        auto* panel=visual(scene,"keyPanel"); QVERIFY(panel);
        digit(3);
        QCOMPARE(scene->property("page").toInt(),6);
        QCOMPARE(panel->property("input").toString(),QString("Ctrl+3"));
        key(Qt::Key_Escape);
#endif
        healthy(studio);
    }
    void cropWithMouse() {
        QTemporaryDir directory; QVERIFY(directory.isValid());
        const auto store=directory.filePath("settings");
        auto config=AppConfig::defaults(); config.motion=3;
        config.libraryPath=directory.filePath("collection");
        QString error; QVERIFY(ConfigStore(store).save(config,error));
        QVERIFY(QDir().mkpath(config.libraryPath)); QVERIFY(sample(config.libraryPath+"/Cadrage.mp4"));
        Studio studio(store,true);
        QVERIFY(studio.initialize());
        studio.show();
        auto* const scene=visual(studio.rootObject(),"scene"); QVERIFY(scene);
        auto& shelf=studio.clips(); auto& deck=studio.player();
        QTRY_COMPARE_WITH_TIMEOUT(shelf.count(),1,5000);
        shelf.select(shelf.at(0)->path());
        QTRY_VERIFY_WITH_TIMEOUT(deck.ready(),5000);
        scene->setProperty("page",3);
        auto* tabs=visual(scene,"editPanels"); QVERIFY(tabs);
        const auto point=[](QQuickItem* item,qreal x,qreal y) {
            return item->mapToScene({item->width()*x,item->height()*y}).toPoint();
        };
        QTest::mouseClick(&studio,Qt::LeftButton,Qt::NoModifier,point(tabs,.625,.5));
        auto* image=visual(scene,"cropBox"); QVERIFY(image);
        const auto drag=[&](QPoint start,QPoint end){
            QTest::mousePress(&studio,Qt::LeftButton,Qt::NoModifier,start);
            QTest::mouseMove(&studio,(start+end)/2,23);
            QTest::mouseMove(&studio,end,29);
            QTest::mouseRelease(&studio,Qt::LeftButton,Qt::NoModifier,end);
        };
        const QRect original(0,0,640,360);
        QCOMPARE(deck.edit().crop,original);
        drag(point(image,.25,.25),point(image,.75,.75));
        const auto half=deck.edit().crop;
        QVERIFY(qAbs(half.width()-320)<=2 && qAbs(half.height()-180)<=2);
        QVERIFY(press(studio,"editorUndo"));
        QCOMPARE(deck.edit().crop,original);
        // Trace a free-form rectangle from bottom right to top left.
        for (const bool keep:{false,true}) {
            QVERIFY(press(studio,"frameInDetail"));
            QVERIFY(press(studio,"cropFormat"));
            QVERIFY(press(studio,"option0"));
            auto* full=visual(scene,"video-crop"); QVERIFY(full);
            auto* box=visual(full,"cropBox"); QVERIFY(box);
            QCOMPARE(full->property("shape").toInt(),-1);
            drag(point(box,.75,.75),point(box,.25,.35));
            const auto draft=full->property("current").toRectF().toRect();
            QVERIFY(qAbs(draft.width()-320)<=2 && qAbs(draft.height()-144)<=2);
            drag(point(box,.5,.5),point(box,.625,.55));
            const auto result=full->property("current").toRectF().toRect();
            QCOMPARE(result.size(),draft.size());
            QVERIFY(qAbs(result.x()-240)<=3 && qAbs(result.y()-144)<=3);
            QCOMPARE(deck.edit().crop,original);
            QVERIFY(press(studio,keep?"applyFraming":"discardFraming"));
            QVERIFY(!visual(scene,"video-crop"));
            QCOMPARE(deck.edit().crop,keep?result:original);
            if (keep) {
                QVERIFY(press(studio,"editorUndo")); QCOMPARE(deck.edit().crop,original);
                QVERIFY(press(studio,"editorRedo")); QCOMPARE(deck.edit().crop,result);
            }
        }
        QVERIFY(validateEdit(deck.source(),deck.edit()).isEmpty());
        healthy(studio);
    }
    void gameLogos() {
        QTemporaryDir directory; QVERIFY(directory.isValid());
        const auto store=directory.filePath("settings");
        auto config=AppConfig::defaults(); config.motion=3;
        config.libraryPath=directory.filePath("collection");
        const auto exe=QCoreApplication::applicationFilePath();
        config.replayGames={exe};
        const auto name=QFileInfo(exe).completeBaseName();
#ifdef Q_OS_WIN
        const auto local=gameIconSources({gameKey(name),"clipsappquick","game"},{exe,"//invalid/none/Game.exe","relative/Game.exe",directory.filePath("Game.exe")});
        QCOMPARE(local.size(),1);
        QCOMPARE(QDir::fromNativeSeparators(local.value(gameKey(name))),exe);
#endif
        const auto gameFolder=config.libraryPath+"/"+name;
        QVERIFY(QDir().mkpath(gameFolder)); QVERIFY(sample(gameFolder+"/Partie.mp4",true));
        QString error; QVERIFY(ConfigStore(store).save(config,error));
        for (int pass=0; pass<2; ++pass) {
            Studio studio(store,true); QVERIFY(studio.initialize()); studio.show();
            auto& shelf=studio.clips();
            QTRY_COMPARE_WITH_TIMEOUT(shelf.count(),1,5000);
            QTRY_VERIFY_WITH_TIMEOUT(!shelf.games().at(0).toMap()["logo"].toString().isEmpty(),4500);
            auto group=shelf.games().first().toMap();
            QCOMPARE(group["name"].toString(),name);
            if (pass) {
                QTRY_VERIFY_WITH_TIMEOUT(shelf.games().first().toMap()["logo"].toString().startsWith("file:"),1500);
                QTest::qWait(270); studio.grabWindow();
                auto* game=visual(studio.rootObject(),"game-"+name);
                QVERIFY(game);
                QTest::mouseClick(&studio,Qt::RightButton,Qt::NoModifier,centre(game));
                QTest::qWait(170); studio.grabWindow();
                QTest::qWait(60); studio.grabWindow();
                if (qEnvironmentVariableIsSet("CLIPSAPP_STUDIO_DEMO"))
                    QVERIFY(studio.grabWindow().save(QCoreApplication::applicationDirPath()+"/ui-previews/qml-game-icon.png"));
                QVERIFY(visual(studio.rootObject(),"menu"));
                QVERIFY(visual(studio.rootObject(),"option0"));
                QVERIFY(press(studio,"option2"));
                QTRY_VERIFY_WITH_TIMEOUT(shelf.games().first().toMap()["logo"].toString().startsWith("image://art/"),2500);
                group=shelf.games().first().toMap();
                QVERIFY(QFileInfo::exists(directory.filePath("logo.png")));
            }
            QVERIFY(group["logo"].toString().startsWith("image://art/badge/app"));
            QCOMPARE(shelf.at(0)->details()["logo"],group["logo"]);
            const QDir folder(store+"/cache/game-icons");
            const auto cache=folder.entryList({"game-*.png"},QDir::Files);
            QCOMPARE(cache.size(),1);
            const QImage icon(folder.filePath(cache.first()));
            QVERIFY(!icon.isNull() && icon.width()<=64 && icon.height()<=64);
            studio.grabWindow(); healthy(studio);
            if (!pass) {
                const auto badge=directory.filePath("logo.png");
                QImage original(240,240,QImage::Format_RGB32); original.fill("#6778ee"); QVERIFY(original.save(badge));
                QVERIFY(studio.setGameLogo(name,badge));
                const auto userIcon=shelf.games().first().toMap()["logo"].toString();
                QVERIFY(userIcon.startsWith("file:")); QVERIFY(userIcon!=group["logo"]);
                QCOMPARE(shelf.at(0)->details()["logo"],userIcon);
                QVERIFY(!studio.setGameLogo(name,config.libraryPath+"/invalid.ico"));
                QCOMPARE(shelf.at(0)->details()["logo"],userIcon);
                const QImage saved(QUrl(userIcon).toLocalFile());
                QCOMPARE(saved.size(),QSize(96,96)); QCOMPARE(saved.pixelColor(32,32),QColor("#6778ee"));
                QCOMPARE(QImage(badge).size(),original.size());
                QTest::qWait(150); studio.grabWindow(); healthy(studio);
                config.replayGames.clear();
                QVERIFY(ConfigStore(store).save(config,error));
            }
        }
    }
    void manyGames() {
        QTest::failOnWarning(QRegularExpression("DelegateModel::.*"));
        QTemporaryDir directory; QVERIFY(directory.isValid());
        const auto store=directory.filePath("settings");
        auto config=AppConfig::defaults(); config.motion=1;
        config.libraryPath=directory.filePath("collection");
        const auto original=directory.filePath("fixture.mp4");
        QVERIFY(sample(original,true));
        QString error; QVERIFY(ConfigStore(store).save(config,error));
        for (int i=0;i<32;++i) {
            const auto group=config.libraryPath+QString("/Mon tournoi de la semaine %1").arg(i+1,2,10,QLatin1Char('0'));
            QVERIFY(QDir().mkpath(group));
            QVERIFY(QFile::copy(original,group+"/Mon meilleur moment.mp4"));
        }
        Studio studio(store,true); QVERIFY(studio.initialize()); studio.show();
        auto& shelf=studio.clips();
        QTRY_COMPARE_WITH_TIMEOUT(shelf.games().size(),32,4000);
        studio.grabWindow();
        auto* const scene=visual(studio.rootObject(),"scene"); QVERIFY(scene);
        auto* games=visual(scene,"game-list"); QVERIFY(games);
        const auto name=shelf.games().last().toMap()["name"].toString();
        const auto firstName=shelf.games().first().toMap()["name"].toString();
        const auto secondName=shelf.games().at(1).toMap()["name"].toString();
        auto* firstGame=visual(games,"game-"+firstName); QVERIFY(firstGame);
        auto* secondGame=visual(games,"game-"+secondName); QVERIFY(secondGame);
        const auto from=centre(secondGame),to=centre(firstGame);
        QTest::mousePress(&studio,Qt::LeftButton,Qt::NoModifier,from);
        QTest::mouseMove(&studio,to,25);
        auto* line=visual(scene,"library-insertion"); QVERIFY(line);
        // The guide straddles the boundary and must not be clipped by the list.
        QVERIFY(line->parentItem()==games->parentItem());
        QVERIFY(qAbs(line->mapToItem(games,line->boundingRect().center()).y())<1);
        const auto output=QCoreApplication::applicationDirPath()+"/ui-previews";
        QVERIFY(QDir().mkpath(output));
        QVERIFY(studio.grabWindow().save(output+"/qml-game-insertion.png"));
        QTest::mouseRelease(&studio,Qt::LeftButton,Qt::NoModifier,to);
        QTRY_COMPARE_WITH_TIMEOUT(studio.options()["gameOrder"].toStringList().value(0),secondName,1000);
        QVERIFY(!visual(scene,"library-insertion"));
        games->setProperty("contentY",games->property("contentHeight").toDouble()-games->height());
        QTest::qWait(150); studio.grabWindow();
        auto inView=[&]{
            auto* row=visual(games,"game-"+name);
            if (!row) return false;
            const auto pos=row->mapToItem(games,QPointF{});
            return pos.y()>=-.5 && pos.y()+row->height()<=games->height()+.5;
        };
        QVERIFY(inView());
        QSignalSpy groups(&shelf,&Shelf::gamesChanged);
        QVERIFY(press(studio,"game-"+name)); QTest::qWait(350);
        QCOMPARE(shelf.count(),1);
        QCOMPARE(shelf.at(0)->game,name);
        shelf.setGrid(false); studio.grabWindow();
        QTest::qWait(330); studio.favorite({shelf.at(0)->path()},true);
        QCOMPARE(groups.count(),0);
        QVERIFY(inView());
        // Direct scrollbar dragging does not set ListView.moving. Verify
        // alignment on every step, before any animation could settle.
        auto* thumb=visual(scene,"games-scroll"); QVERIFY(thumb);
        auto* fill=visual(scene,"game-highlight"); QVERIFY(fill);
        auto* selected=visual(games,"game-"+name); QVERIFY(selected);
        const auto initial=centre(thumb);
        const auto originalY=games->property("contentY").toDouble();
        QTest::mousePress(&studio,Qt::LeftButton,Qt::NoModifier,initial);
        for (const int dy:{-4,-10,-14,-9,-5,0}) {
            QTest::mouseMove(&studio,initial+QPoint(0,dy),8);
            studio.grabWindow();
            if (dy==-10) QVERIFY(games->property("contentY").toDouble()<originalY-10);
            const auto delta=fill->mapToItem(selected,QPointF{});
            QVERIFY2(qAbs(delta.y()-2)<.3,qPrintable(QString::number(delta.y())));
        }
        QTest::mouseRelease(&studio,Qt::LeftButton,Qt::NoModifier,initial);
        QVERIFY(inView());
        auto* button=visual(scene,"nav-1"); QVERIFY(button);
        auto* freeze=scene->findChild<QQuickItem*>("railFreeze"); QVERIFY(freeze);
        const auto point=centre(button);
        QTest::mousePress(&studio,Qt::LeftButton,Qt::NoModifier,point);
        studio.grabWindow(); QTest::qWait(43); studio.grabWindow();
        if (!studio.software()) QVERIFY(freeze->property("frozen").toBool());
        QTest::mouseRelease(&studio,Qt::LeftButton,Qt::NoModifier,point);
        if (!studio.software()) QVERIFY(freeze->property("fading").toBool());
        QTRY_COMPARE_WITH_TIMEOUT(scene->property("page").toInt(),2,1200);
        QTest::qWait(70);
        QVERIFY(press(studio,"nav-0"));
        QTRY_COMPARE_WITH_TIMEOUT(scene->property("page").toInt(),0,1200);
        QTest::qWait(620); studio.grabWindow();
        games=visual(scene,"game-list"); QVERIFY(games);
        QVERIFY(!freeze->property("active").toBool());
        QVERIFY(inView());
        QCOMPARE(shelf.count(),1);
        QCOMPARE(shelf.at(0)->game,name);
        QCOMPARE(games->property("currentIndex").toInt(),31);
        auto* last=visual(games,"game-"+name); QVERIFY(last);
        const auto start=centre(last);
        QTest::mousePress(&studio,Qt::LeftButton,Qt::NoModifier,start);
        QTest::mouseMove(&studio,start-QPoint(0,49),24);
        QTest::mouseRelease(&studio,Qt::LeftButton,Qt::NoModifier,start-QPoint(0,49));
        QTRY_COMPARE_WITH_TIMEOUT(games->property("currentIndex").toInt(),30,1000);
        AppConfig saved; QVERIFY(ConfigStore(store).load(saved,error));
        QCOMPARE(saved.gameOrder.value(30),name);
        QCOMPARE(shelf.count(),1);
        healthy(studio);
    }
    void newCaptureAndLibraryActions() {
        QTemporaryDir directory; QVERIFY(directory.isValid());
        const auto configPath=directory.filePath("config"); ConfigStore store(configPath);
        auto config=AppConfig::defaults(); config.motion=3;
        const auto root=directory.filePath("local");
        config.libraryPath=root; config.screenshotSound=false; config.clipSavedNotification=false;
        const QString images=screenshotsDirectory(root), share=root+"/Partage Discord";
        QDir dir; QVERIFY(dir.mkpath(root+"/Mon jeu")); QVERIFY(dir.mkpath(images+"/Autre")); QVERIFY(dir.mkpath(share));
        QString error; QVERIFY2(store.save(config,error),qPrintable(error));
        const auto path=root+"/Mon jeu/Extrait.mp4";
        QVERIFY(sample(path,true));
        const auto old=share+"/Copie.discord.mp4"; QVERIFY(QFile::copy(path,old));
        QVERIFY(QFile::copy(path,images+"/Essai.mp4"));
        QImage photo(320,180,QImage::Format_RGB32); photo.fill(Qt::green);
        QVERIFY(photo.save(root+"/Vignette.png"));
        QVERIFY(photo.save(images+"/Autre/Photo.png"));
        LibraryScan videos,shots,copies;
        scanCollections(root,videos,shots,copies);
        QCOMPARE(videos.clips.size(),1); QCOMPARE(videos.clips.first().path,path);
        QCOMPARE(shots.clips.size(),1); QCOMPARE(shots.clips.first().game,QString("Autre"));
        QCOMPARE(copies.clips.size(),1); QCOMPARE(copies.clips.first().path,old);
        QString renamed;
        {
            Studio studio(configPath,true);
            QVERIFY(studio.initialize()); studio.show();
            auto& shelf=studio.clips(); auto& photos=studio.shots(); auto& deck=studio.player();
            QTRY_COMPARE_WITH_TIMEOUT(shelf.count(),1,5000);
            QTRY_COMPARE_WITH_TIMEOUT(photos.count(),1,2000);
            QCOMPARE(studio.operations().oldCopies(),QStringList{old});
            shelf.select(path);
            QTRY_VERIFY_WITH_TIMEOUT(deck.ready(),4500);
            deck.seek(820);
            const auto stable=shelf.single();
            QSignalSpy reset(&shelf,&Shelf::arranged);
            QSignalSpy copied(&studio,&Studio::copyScreenshot);
            photos.setQuery("aucun résultat"); QCOMPARE(photos.count(),0);
            studio.refresh(); studio.still(); studio.refresh();
            QTRY_VERIFY_WITH_TIMEOUT(photos.single(),8000);
            const auto saved=photos.single()->path();
            QCOMPARE(photos.single()->game,QString("Mon jeu"));
            QCOMPARE(photos.count(),2); QCOMPARE(shelf.count(),1);
            QVERIFY(isInside(saved,images)); QCOMPARE(QImage(saved).size(),QSize(160,90));
            QCOMPARE(copied.size(),1);
            QCOMPARE(copied.first().first().value<QImage>().convertToFormat(QImage::Format_RGB32),
                     QImage(saved).convertToFormat(QImage::Format_RGB32));
            QCOMPARE(shelf.single(),stable); QCOMPARE(reset.size(),0);
            QCOMPARE(deck.path(),path);
            auto* scene=visual(studio.rootObject(),"scene"); QVERIFY(scene);
            scene->setProperty("page",2);
            QCOMPARE(photos.single()->path(),saved);
            scene->setProperty("page",3);
            studio.favorite({path},true);
            deck.mark(810,"Le début");
            deck.range(360,1670); deck.flush();
            QTRY_VERIFY_WITH_TIMEOUT(stable->draft,2000);
            scene->setProperty("page",0);
            studio.protect({path},true);
            studio.trashFiles({path}); QCOMPARE(studio.pendingTrash(),0); QVERIFY(QFileInfo::exists(path));
            studio.protect({path},false);
            studio.trashFiles({path},true); QCOMPARE(studio.pendingTrash(),1);
            studio.undoTrash(); QVERIFY(QFileInfo::exists(path));
            // Exercise the actual QML footer and an existing category from the other shelf.
            const auto openFiling=[&] {
                return QMetaObject::invokeMethod(scene,"libraryAction",Q_ARG(QVariant,QVariant("classify")));
            };
            QVERIFY(openFiling());
            QTRY_VERIFY_WITH_TIMEOUT(visual(scene,"file-game-Autre"),1200);
            QVERIFY(press(studio,"file-game-Autre"));
            QVERIFY(press(studio,"file-confirm"));
            QTRY_VERIFY_WITH_TIMEOUT(!scene->property("modal").toBool(),1200);
            QTRY_VERIFY_WITH_TIMEOUT(!studio.filesBusy(),6000);
            QTRY_VERIFY_WITH_TIMEOUT(shelf.single() && shelf.single()->game=="Autre",4000);
            QVERIFY(isInside(shelf.single()->path(),root+"/Autre"));
            QVERIFY(openFiling());
            auto* field=visual(scene,"file-entry"); QVERIFY(field);
            QVERIFY(field->setProperty("text","   Un autre jeu   "));
            QVERIFY(press(studio,"file-confirm"));
            QTRY_VERIFY_WITH_TIMEOUT(!scene->property("modal").toBool(),1200);
            QTRY_VERIFY_WITH_TIMEOUT(!studio.filesBusy(),6000);
            QTRY_VERIFY_WITH_TIMEOUT(shelf.single() && shelf.single()->game=="Un autre jeu",4000);
            const auto moved=shelf.single()->path();
            QVERIFY(moved!=path && QFileInfo::exists(moved));
            QVERIFY(!QFileInfo::exists(path));
            QVERIFY(shelf.single()->draft && shelf.single()->favorite);
            QTRY_VERIFY_WITH_TIMEOUT(deck.ready(),4000);
            studio.classify({moved},"Un autre jeu");
            QTRY_VERIFY_WITH_TIMEOUT(!studio.filesBusy(),6000);
            QTRY_VERIFY_WITH_TIMEOUT(deck.ready(),4000);
            QCOMPARE(deck.path(),moved);
            QCOMPARE(deck.begin(),360);
            studio.renameFile(moved,"Séquence 1");
            QTRY_VERIFY_WITH_TIMEOUT(!studio.filesBusy(),6000);
            QTRY_VERIFY_WITH_TIMEOUT(shelf.single() && shelf.single()->file.name=="Séquence 1",4500);
            renamed=shelf.single()->path();
            QVERIFY(isInside(renamed,root)); QVERIFY(QFileInfo::exists(renamed));
            QTRY_VERIFY_WITH_TIMEOUT(deck.ready(),4000);
            QCOMPARE(deck.path(),renamed); QCOMPARE(deck.begin(),360); QCOMPARE(deck.end(),1670);
            QCOMPARE(deck.marks().first().toMap()["label"].toString(),QString("Le début"));
            healthy(studio);
        }
        {
            Studio reopened(configPath,true);
            QVERIFY(reopened.initialize()); reopened.show();
            auto& shelf=reopened.clips();
            QTRY_COMPARE_WITH_TIMEOUT(shelf.count(),1,4500);
            shelf.setQuery("debut"); QCOMPARE(shelf.count(),1);
            shelf.select(renamed);
            QVERIFY(shelf.single() && shelf.single()->favorite && shelf.single()->draft);
            QTRY_VERIFY_WITH_TIMEOUT(reopened.player().ready(),4000);
            QCOMPARE(reopened.player().begin(),360); QCOMPARE(reopened.player().end(),1670);
            QCOMPARE(reopened.shots().count(),2);
            healthy(reopened);
        }
    }
    void interfaceLanguage() {
        QTemporaryDir directory; QVERIFY(directory.isValid());
        const auto session=directory.filePath("session");
        auto config=AppConfig::defaults(); config.motion=3;
        config.language="en"; config.libraryPath=directory.filePath("clips");
        config.profiles.first().name="Jeux de l’été";
        QVERIFY(QDir().mkpath(config.libraryPath));
        QString error; QVERIFY(ConfigStore(session).save(config,error));
        Studio studio(session,true); QVERIFY(studio.initialize()); studio.show();
        auto* const scene=visual(studio.rootObject(),"scene"); QVERIFY(scene);
        const auto output=QCoreApplication::applicationDirPath()+"/ui-previews";
        QVERIFY(QDir().mkpath(output));
        for (const int page:{0,2,5,20,26,6}) {
            scene->setProperty("page",page);
            QTest::qWait(95);
            QVERIFY(!studio.grabWindow().isNull());
            if (page==26) QVERIFY(studio.grabWindow().save(output+"/qml-release-notes-en.png"));
        }
        for (int detail=0;detail<=4;++detail) {
            scene->setProperty("detail",detail);
            QTest::qWait(125);
            QVERIFY(!studio.grabWindow().isNull());
        }
        QTRY_VERIFY_WITH_TIMEOUT(visual(scene,"interface-language"),1200);
        auto* choice=visual(scene,"interface-language");
        QCOMPARE(choice->property("text").toString(),QString("English"));
        QCOMPARE(visual(scene,"settings-1")->property("text").toString(),QString("Audio tracks"));
        QVERIFY(studio.grabWindow().save(output+"/qml-settings-en.png"));
        QVERIFY(QMetaObject::invokeMethod(choice,"picked",Q_ARG(int,1)));
        QTRY_COMPARE_WITH_TIMEOUT(visual(scene,"settings-1")->property("text").toString(),QString("Pistes audio"),1200);
        QVERIFY(studio.dirty());
        studio.revertConfig();
        QTRY_COMPARE_WITH_TIMEOUT(choice->property("text").toString(),QString("English"),1200);
        QCOMPARE(visual(scene,"settings-4")->property("text").toString(),QString("System"));
        QVERIFY(!studio.dirty());
        studio.preferences()->set("language","fr");
        QVERIFY(studio.saveConfig(false));
        AppConfig saved; QVERIFY(ConfigStore(session).load(saved,error));
        QCOMPARE(saved.language,QString("fr"));
        QCOMPARE(saved.profiles.first().name,QString("Jeux de l’été"));
        healthy(studio);
    }
    void playerLinkOnly() {
        using Host=WebShare::Host;
        QVERIFY(WebShare::accepts(Host::Catbox,200'000'000));
        QVERIFY(!WebShare::accepts(Host::Catbox,200'000'001));
        QVERIFY(!WebShare::accepts(Host::Catbox,0));
        QVERIFY(WebShare::accepts(Host::Gofile,200'000'001));
        QCOMPARE(WebShare::catboxLink("https://files.catbox.moe/abc123.mp4\r\n"),QString("https://files.catbox.moe/abc123.mp4"));
        for (const auto* link:{"","https://files.catbox.moe.test/abc123.mp4","https://files.catbox.moe/abc123.mp4?foo",
                              "http://files.catbox.moe/abc123.mp4","https://files.catbox.moe/abc123.mp4\nerror",
                              "https://files.catbox.moe/no.jpg","https://files.catbox.moe/../abc.mp4"})
            QVERIFY(WebShare::catboxLink(link).isEmpty());
        const auto page=[](const QString& code,QString parent="Test6789",QString mime="video/mp4") {
            return QJsonDocument(QJsonObject{{"status","ok"},{"data",QJsonObject{
                {"type","file"},{"code",code},{"guestToken","not-for-display"},{"size",10000},
                {"downloadPage","https://gofile.io/d/Test6789"},{"directLink","https://invalid.example/clip.mp4"},
                {"parentFolderCode",parent},{"mimetype",mime}}}}).toJson();
        };
        QCOMPARE(WebShare::playerPage(page("Clip1234"),10000),QString("https://gofile.io/d/Clip1234"));
        for (const auto* code:{"","Test6789","abc","clip/123","../M2398","ABCDEFGH\n","AbC1?xyz","ab#exploit","https://invalid.example"})
            QVERIFY(WebShare::playerPage(page(code),10000).isEmpty());
        QVERIFY(WebShare::playerPage(page("Clip1234"),10001).isEmpty());
        QVERIFY(WebShare::playerPage(page("Clip1234","Test6789","text/plain"),10000).isEmpty());
        QVERIFY(WebShare::playerPage("<html>blocked</html>",10000).isEmpty());
        QVERIFY(WebShare::playerPage(page("Clip1234")+QByteArray(65537,' '),10000).isEmpty());
    }
    void sharingInStudio() {
        QTemporaryDir directory; QVERIFY(directory.isValid());
        const auto session=directory.filePath("session");
        auto config=AppConfig::defaults(); config.motion=3;
        config.libraryPath=directory.filePath("clips");
        QVERIFY(QDir().mkpath(config.libraryPath));
        const auto clip=config.libraryPath+"/Arrêt au buzzer.mp4";
        // Source container, stream and chapter fields can contain personal details.
        // Cover both encoding a selection and remuxing an original AVC stream.
        const auto source=directory.filePath("generated.mp4");
        QVERIFY(sample(source,true));
        QFile tags(directory.filePath("chapters.txt")); QVERIFY(tags.open(QIODevice::WriteOnly));
        QVERIFY(tags.write(";FFMETADATA1\n[CHAPTER]\nTIMEBASE=1/1000\nSTART=0\nEND=2000\ntitle=PrivateChapter\n")>0);
        tags.close();
        QProcess mux;
        mux.start(QCoreApplication::applicationDirPath()+"/ffmpeg.exe",
                  {"-nostdin","-loglevel","error","-i",source,"-f","ffmetadata","-i",tags.fileName(),
                   "-map","0","-map_chapters","1","-c:a","copy","-c:v","libopenh264","-pix_fmt","yuv420p",
                   "-metadata","title=PrivateTitle","-metadata:s:v:0","handler_name=PrivateVideo",
                   "-metadata:s:a:0","handler_name=PrivateMic",clip});
        QVERIFY(mux.waitForFinished(20000)); QCOMPARE(mux.exitCode(),0);
        QFile input(clip); QVERIFY(input.open(QIODevice::ReadOnly));
        const auto original=input.readAll(); input.close();
        for (const auto* tag:{"PrivateTitle","PrivateVideo","PrivateMic","PrivateChapter"}) QVERIFY(original.contains(tag));
        // A valid 192 MiB MP4 'free' atom takes the file over the decimal limit
        // without allocating a large buffer or encoding minutes of video.
        const auto big=config.libraryPath+"/Grand exemple.mp4";
        QVERIFY(QFile::copy(clip,big));
        QFile padded(big); QVERIFY(padded.open(QIODevice::ReadWrite));
        QVERIFY(padded.seek(original.size()));
        QCOMPARE(padded.write(QByteArray::fromHex("0c00000066726565")),8);
        QVERIFY(padded.resize(original.size()+0x0c000000)); padded.close();
        const auto bigKey=ThumbnailCache::keyFor(big);
        QString error; QVERIFY(ConfigStore(session).save(config,error));
        Studio studio(session,true); QVERIFY(studio.initialize()); studio.show();
        auto& shelf=studio.clips(); auto& deck=studio.player();
        QTRY_COMPARE_WITH_TIMEOUT(shelf.count(),2,5000);
        shelf.select(clip);
        QTRY_VERIFY_WITH_TIMEOUT(deck.ready(),6000);
        deck.range(300,1400); deck.flush();
        auto* const scene=visual(studio.rootObject(),"scene"); QVERIFY(scene);
        auto& operation=studio.operations(); auto& share=operation.webShare();
        const auto open=[&] { return QMetaObject::invokeMethod(scene,"libraryAction",Q_ARG(QVariant,QVariant("publish"))); };
        const auto output=QCoreApplication::applicationDirPath()+"/ui-previews";
        QVERIFY(QDir().mkpath(output));
        const auto initialKey=ThumbnailCache::keyFor(clip);
        QVERIFY(open());
        QTRY_VERIFY_WITH_TIMEOUT(visual(scene,"share-panel"),1200);
        QVERIFY(press(studio,"share-send")); // isolated without a loopback fixture
        QCOMPARE(share.phase(),QString("failed")); QVERIFY(share.link().isEmpty());
        QVERIFY(QMetaObject::invokeMethod(scene,"clear"));
        QTRY_VERIFY_WITH_TIMEOUT(!scene->property("modal").toBool(),1100);
        QTcpServer local; QVERIFY(local.listen(QHostAddress::LocalHost,0));
        share.useTestServer(local.serverPort());
        for (int attempt=0;attempt<6;++attempt) {
            const bool catbox=attempt>=4;
            if (attempt==5) {
                shelf.select(big);
                QTRY_VERIFY_WITH_TIMEOUT(deck.ready() && deck.path()==big,6000);
            }
            if (attempt==4) {
                studio.preferences()->set("language","en");
                QVERIFY(studio.saveConfig(false));
                AppConfig saved; QVERIFY(ConfigStore(session).load(saved,error));
                QCOMPARE(saved.language,QString("en"));
            }
            if (attempt==2) { deck.range(0,deck.duration()); deck.flush(); }
            if (attempt!=3) QVERIFY(open());
            QTRY_VERIFY_WITH_TIMEOUT(visual(scene,"share-send"),1000);
            QVERIFY(visual(scene,"share-send")->property("available").toBool());
            if (!attempt) {
                QTest::qWait(250);
                QVERIFY(studio.grabWindow().save(output+"/qml-v1-share.png"));
            }
            if (attempt==1) {
                auto* toggle=visual(scene,"share-audio"); QVERIFY(toggle);
                QTest::mouseClick(&studio,Qt::LeftButton,Qt::NoModifier,
                    toggle->mapToScene(QPointF(toggle->width()-22,toggle->height()/2)).toPoint());
                QVERIFY(!visual(scene,"share-panel")->property("withSound").toBool());
            }
            QVERIFY(!visual(scene,"gofileRange"));
            QVERIFY(!visual(visual(scene,"share-panel"),"review-range"));
            if (catbox) {
                QCOMPARE(visual(scene,"share-send")->property("text").toString(),QString("Upload to GoFile"));
                QVERIFY(press(studio,"host-catbox"));
                QCOMPARE(visual(scene,"share-send")->property("text").toString(),QString(attempt==5?"Compress and upload":"Upload to Catbox"));
                QCOMPARE(!!visual(scene,"share-warning"),attempt==5);
                QTest::qWait(250);
                QVERIFY(studio.grabWindow().save(output+(attempt==5?"/qml-catbox-compress.png":"/qml-v1-catbox.png")));
            }
            QVERIFY(!local.hasPendingConnections());
            QVERIFY(press(studio,"share-send"));
            QVERIFY(operation.running()); QVERIFY(operation.uses(attempt==5?big:clip));
            QTRY_VERIFY2_WITH_TIMEOUT(local.hasPendingConnections() || !share.busy(),qPrintable(share.problem()),17000);
            QVERIFY2(local.hasPendingConnections(),qPrintable(share.problem()));
            auto* client=local.nextPendingConnection(); QVERIFY(client);
            QByteArray request;
            auto received=[&] {
                request+=client->readAll();
                const auto split=request.indexOf("\r\n\r\n");
                if (split<0) return false;
                const auto header=request.left(split).toLower();
                const auto start=header.indexOf("content-length:");
                if (start<0) return false;
                const auto length=header.mid(start+15).split('\n').first().trimmed().toLongLong();
                return length>0 && request.size()>=split+4+length;
            };
            QTRY_VERIFY_WITH_TIMEOUT(received(),4500);
            QVERIFY(request.startsWith(catbox?"POST /user/api.php HTTP/1.1":"POST /uploadfile HTTP/1.1"));
            QVERIFY(!request.contains("buzzer") && !request.contains(config.libraryPath.toUtf8()));
            if (catbox) {
                QVERIFY(request.contains("name=\"reqtype\"\r\n\r\nfileupload"));
                QVERIFY(request.contains("name=\"fileToUpload\"; filename=\"clip.mp4\""));
            } else QVERIFY(request.contains("name=\"file\"; filename=\"clip.mp4\""));
            QVERIFY(request.contains("video/mp4"));
            const auto body=request.mid(request.indexOf("\r\n\r\n")+4);
            const auto start=body.indexOf("\r\n\r\n",body.indexOf("filename=\"clip.mp4\""))+4;
            const auto bytes=body.mid(start,body.lastIndexOf("\r\n--")-start);
            QVERIFY(bytes.size()>2048);
            if (catbox) QVERIFY(bytes.size()<=WebShare::catboxLimit());
            QVERIFY(!bytes.contains(mixedMark)); QVERIFY(!bytes.contains("chpl"));
            const auto exported=directory.filePath(QString("sent%1.mp4").arg(attempt));
            QFile tmp(exported); QVERIFY(tmp.open(QIODevice::WriteOnly)); QCOMPARE(tmp.write(bytes),bytes.size()); tmp.close();
            const auto info=ClipReader(exported,false).info();
            QCOMPARE(info.videoCodec,QString("h264")); QVERIFY(info.browserAvc);
            if (attempt>=2) QVERIFY(qAbs(info.durationMs-deck.duration())<120);
            else QVERIFY(info.durationMs>980 && info.durationMs<1250);
            for (const auto* tag:{"PrivateTitle","PrivateVideo","PrivateMic","PrivateChapter"})
                QVERIFY2(!bytes.contains(tag),tag);
            QCOMPARE(info.audio.size(),attempt==1?0:1);
            if (attempt!=1) QCOMPARE(info.audio.first().codec,QString("aac"));
            if (attempt==1) {
                QVERIFY(press(studio,"share-cancel"));
                QTRY_VERIFY_WITH_TIMEOUT(!share.busy(),2000);
                QCOMPARE(share.phase(),QString("cancelled")); QVERIFY(share.link().isEmpty());
            } else {
                const auto payload=catbox?QByteArray("https://files.catbox.moe/abc123.mp4\n"):QJsonDocument(QJsonObject{{"status","ok"},{"data",QJsonObject{
                    {"type","file"},{"mimetype","video/mp4"},{"size",double(bytes.size())},
                    {"code","Clip1234"},{"parentFolderCode","Test6789"},{"guestToken","not-for-display"}}}}).toJson();
                const auto status=attempt==2?QByteArray("302 Found\r\nLocation: /wrong"):QByteArray("200 OK");
                client->write("HTTP/1.1 "+status+"\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: "
                             +QByteArray::number(payload.size())+"\r\n\r\n"+payload);
                client->disconnectFromHost();
                QTRY_VERIFY_WITH_TIMEOUT(!share.busy(),3000);
                if (attempt==2) {
                    QCOMPARE(share.phase(),QString("failed")); QVERIFY(share.link().isEmpty()); continue;
                }
                QCOMPARE(share.phase(),QString("ready"));
                QCOMPARE(share.link(),QString(catbox?"https://files.catbox.moe/abc123.mp4":"https://gofile.io/d/Clip1234"));
                auto* result=visual(scene,"share-url"); QVERIFY(result);
                QCOMPARE(result->property("text").toString(),share.link());
                if (!attempt) {
                    QTest::qWait(240);
                    QVERIFY(studio.grabWindow().save(output+"/qml-v1-link.png"));
                }
                QVERIFY(!share.copyLink()); // never overwrite the real Windows clipboard
                QVERIFY(press(studio,"share-copy")); QCOMPARE(result->property("selectedText").toString(),share.link());
            }
            QVERIFY(!operation.running()); QVERIFY(!operation.uses(clip));
            QVERIFY(QMetaObject::invokeMethod(scene,"clear")); QVERIFY(!scene->property("modal").toBool());
            QVERIFY(share.link().isEmpty()); QCOMPARE(ThumbnailCache::keyFor(clip),initialKey);
            QCOMPARE(ThumbnailCache::keyFor(big),bigKey);
        }
        shelf.select(clip);
        QTRY_VERIFY_WITH_TIMEOUT(deck.ready() && deck.path()==clip,6000);
        scene->setProperty("page",3);
        QVERIFY(QMetaObject::invokeMethod(scene,"openShare",Q_ARG(QVariant,QVariant(QStringList{clip}))));
        QTRY_VERIFY_WITH_TIMEOUT(visual(scene,"share-send"),1200);
        const auto initialLength=deck.length();
        deck.shareRange(300,1400);
        QCOMPARE(deck.length(),initialLength);
        QVERIFY(QMetaObject::invokeMethod(scene,"clear"));
        QCOMPARE(deck.length(),initialLength);
        studio.preferences()->set("language","fr");
        scene->setProperty("page",0);
        QVERIFY(open());
        // Changing the selected file on disk requires a fresh confirmation.
        operation.publishClip(clip,"wrong-key",true);
        QVERIFY(!operation.running()); QVERIFY(!local.hasPendingConnections());
        QVERIFY(press(studio,"share-discord"));
        QTRY_COMPARE_WITH_TIMEOUT(scene->property("page").toInt(),11,900);
        QVERIFY(!local.hasPendingConnections());
        healthy(studio);
    }
    void deletionAndClipDefaults() {
        QTemporaryDir directory; QVERIFY(directory.isValid());
        const auto session=directory.filePath("session");
        const auto root=directory.filePath("library");
        const auto folder=screenshotsDirectory(root)+"/Test";
        QVERIFY(QDir().mkpath(folder));
        auto settings=AppConfig::defaults(); settings.motion=3; settings.libraryPath=root;
        settings.recordSound=settings.screenshotSound=settings.clipSavedNotification=false;
        ConfigStore store(session);
        QString error; QVERIFY2(store.save(settings,error),qPrintable(error));
        QImage photo(320,180,QImage::Format_RGB32); photo.fill(Qt::green);
        const auto a=folder+"/A.png", b=folder+"/B.png", c=folder+"/C.png";
        for (const auto& file:{a,b,c}) QVERIFY(photo.save(file));
        const auto clip=root+"/Test.mp4"; QVERIFY(sample(clip));
        // Use an isolated stand-in. No file in this test enters the Windows recycle bin.
        const auto toBin=[=](const QString& path,QString&){
            return isInside(path,root) && QFile::rename(path,path+".recycled");
        };
        {
            Studio studio(session,true,toBin);
            QVERIFY(studio.initialize()); studio.show();
            auto* scene=visual(studio.rootObject(),"scene"); QVERIFY(scene);
            auto& photos=studio.shots(); auto& shelf=studio.clips();
            QTRY_COMPARE_WITH_TIMEOUT(photos.count(),3,5000);
            QTRY_COMPARE_WITH_TIMEOUT(shelf.count(),1,5000);
            const auto action=[&](const char* command) {
                return QMetaObject::invokeMethod(scene,"libraryAction",Q_ARG(QVariant,QVariant(command)));
            };
            scene->setProperty("page",2);
            photos.select(a);
            QVERIFY(action("permanent")); QCOMPARE(studio.pendingTrash(),1);
            QVERIFY(!scene->property("modal").toBool());
            QTRY_VERIFY_WITH_TIMEOUT(visual(scene,"undo-delete"),1200);
            QVERIFY(press(studio,"undo-delete"));
            QCOMPARE(studio.pendingTrash(),0); QVERIFY(QFileInfo::exists(a));
            QVERIFY(action("trash")); QCOMPARE(studio.pendingTrash(),0);
            QTRY_VERIFY_WITH_TIMEOUT(!studio.filesBusy(),4000);
            QVERIFY(QFileInfo::exists(a+".recycled"));
            QTRY_COMPARE_WITH_TIMEOUT(photos.count(),2,4000);
            studio.preferences()->set("permanentDelete",true);
            studio.preferences()->set("screenshotToClipboard",false);
            QVERIFY(studio.saveConfig(false));
            QVERIFY(scene->property("permanentDelete").toBool());
            photos.select(b); QVERIFY(action("trash")); QCOMPARE(studio.pendingTrash(),1);
            QTest::qWait(700);
            auto* countdown=visual(scene,"pending-trash"); QVERIFY(countdown);
            QVERIFY(countdown->property("fraction").toReal()<.95);
            photos.select(c); QVERIFY(action("trash")); QCOMPARE(studio.pendingTrash(),2);
            QVERIFY(countdown->property("fraction").toReal()>.98);
            photos.choose({b,c});
            QCOMPARE(photos.selection().size(),2);
            QVERIFY(action("trash")); QCOMPARE(studio.pendingTrash(),2);
            // The focusedShortcuts test checks Ctrl+Z on a virtual display.
            QVERIFY(press(studio,"undo-delete"));
            QTRY_COMPARE_WITH_TIMEOUT(studio.pendingTrash(),0,800);
            QVERIFY(QFileInfo::exists(b) && QFileInfo::exists(c));
            QVERIFY(action("trash")); QCOMPARE(studio.pendingTrash(),2);
            auto* const banner=visual(scene,"pending-trash"); QVERIFY(banner);
            QTest::qWait(320);
            QVERIFY(studio.grabWindow().save(QCoreApplication::applicationDirPath()+"/ui-previews/qml-v1-delete.png"));
            QVERIFY(QFileInfo::exists(b) && QFileInfo::exists(c));
            QTRY_COMPARE_WITH_TIMEOUT(studio.pendingTrash(),0,6400);
            QTRY_VERIFY_WITH_TIMEOUT(!studio.filesBusy(),4500);
            QTRY_COMPARE_WITH_TIMEOUT(photos.count(),0,4500);
            QVERIFY(!QFileInfo::exists(b) && !QFileInfo::exists(c));
            QVERIFY(!QFileInfo::exists(b+".recycled") && !QFileInfo::exists(c+".recycled"));
            healthy(studio);
        }
        {
            Studio studio(session,true,toBin); QVERIFY(studio.initialize()); studio.show();
            QSignalSpy copied(&studio,&Studio::copyScreenshot);
            auto& clips=studio.clips();
            QTRY_COMPARE_WITH_TIMEOUT(clips.count(),1,4000);
            clips.select(clip);
            QTRY_VERIFY_WITH_TIMEOUT(studio.player().ready(),4500);
            studio.still(); QTRY_COMPARE_WITH_TIMEOUT(studio.shots().count(),1,8000);
            QVERIFY(copied.isEmpty());
            QVERIFY(QFileInfo::exists(studio.shots().at(0)->path()));
            studio.trashFiles({clip}); QCOMPARE(studio.pendingTrash(),1);
            studio.hide(); QCOMPARE(studio.pendingTrash(),0);
            QVERIFY(QFileInfo::exists(clip));
            studio.trashFiles({clip},false); QCOMPARE(studio.pendingTrash(),0);
            QTRY_VERIFY_WITH_TIMEOUT(!studio.filesBusy(),4500);
            QVERIFY(QFileInfo::exists(clip+".recycled"));
            healthy(studio);
        }
    }
    void logoPreservesStereoMix() {
        QFile source(":/sounds/Signature.wav");
        QVERIFY(source.open(QIODevice::ReadOnly));
        const auto original = source.readAll();
        const auto wav = clipSavedSoundWave("Signature", 50);
        const auto silent = clipSavedSoundWave("Signature", 0);
        QCOMPARE(wav.size(), original.size());
        QCOMPARE(wav.left(44), original.left(44));
        QCOMPARE(qFromLittleEndian<quint16>(wav.constData() + 22), 2);
        QCOMPARE(qFromLittleEndian<quint32>(wav.constData() + 24), 48000u);
        QCOMPARE(silent.mid(44), QByteArray(wav.size() - 44, 0));
        const auto sample = [](const QByteArray& data, int at) {
            return int(qFromLittleEndian<qint16>(data.constData() + at));
        };
        int peak = 0;
        bool stereo = false;
        for (int i = 44; i + 3 < original.size(); i += 4) {
            const int left = sample(original, i), right = sample(original, i + 2);
            peak = std::max({peak, std::abs(left), std::abs(right)});
            stereo |= left != right;
        }
        QVERIFY(stereo && peak > 0);
        const double gain = 0.513 * 0.25 * 32767 / peak;
        for (int i = 44; i + 1 < wav.size(); i += 2)
            if (std::abs(sample(wav, i) - sample(original, i) * gain) > 0.501)
                QFAIL("Logo playback must preserve both channels with one volume adjustment");
        const auto twice = clipSavedSoundWave("Signature", 50, 2);
        QCOMPARE(twice.size(), 44 + 2 * (wav.size() - 44) + 3360 * 4);
        QVERIFY(twice.endsWith(wav.mid(44)));
    }
    void secretLogo() {
        QTemporaryDir directory; QVERIFY(directory.isValid());
        auto config=AppConfig::defaults(); config.libraryPath=directory.filePath("library");
        QVERIFY(QDir().mkpath(config.libraryPath));
        const auto session=directory.filePath("session");
        QString error; QVERIFY2(ConfigStore(session).save(config,error),qPrintable(error));
        Studio studio(session,true); QVERIFY(studio.initialize()); studio.show();
        auto* const brand=visual(studio.rootObject(),"brand"); QVERIFY(brand);
        QVERIFY(QFileInfo::exists(":/sounds/Signature.wav"));
        for (int i=0;i<2;++i) QVERIFY(press(studio,"logo-hit"));
        QTest::qWait(600);
        QCOMPARE(brand->property("clicks").toInt(),0);
        for (int i=0;i<6;++i) {
            QVERIFY(press(studio,"logo-hit")); QTest::qWait(35);
            QVERIFY(!brand->property("celebrating").toBool());
        }
        QVERIFY(press(studio,"logo-hit"));
        QVERIFY(brand->property("celebrating").toBool());
        QTest::qWait(140);
        QVERIFY(brand->property("burst").toDouble()>0);
        QVERIFY(studio.grabWindow().save(QCoreApplication::applicationDirPath()+"/ui-previews/qml-v1-signature.png"));
        QTRY_VERIFY_WITH_TIMEOUT(!brand->property("celebrating").toBool(),1800);
        QVERIFY(!brand->property("clicks").toInt());
        healthy(studio);
    }
    void previewSeeks() {
        QTemporaryDir directory; QVERIFY(directory.isValid());
        const auto path=directory.filePath("Preview.mp4");
        QVERIFY(sample(path,true));
        std::atomic_bool stop{false};
        // Collecting the filmstrip must not alter the decoder's precise output.
        ClipAnalysis strip;
        const auto cells=timelineImages(path,stop,0,2000,10,[&](const ClipAnalysis& frame){strip=frame;});
        QCOMPARE(cells.size(),10);
        QVERIFY(!strip.previews.isEmpty() && strip.previews.size()<=96);
        qsizetype bytes=0;
        for (auto i=strip.previews.cbegin(); i!=strip.previews.cend(); ++i) {
            QVERIFY(i.key()>=0 && i.key()<2000);
            QVERIFY(!i->isNull() && i->width()<=192 && i->height()<=108);
            bytes+=i->sizeInBytes();
        }
        QVERIFY(bytes<=8*1024*1024);
        ClipReader original(path,ClipReader::Snapshot{});
        original.setFrameOutput({{256,144},{},false});
        for (int i=0; i<cells.size(); ++i) {
            const auto time=i*200;
            original.seek(time);
            original.readUntil(time+1,stop,true,-1,time);
            QVERIFY(!cells[i].isNull());
            QCOMPARE(cells[i],original.frameAt(time));
        }
        ClipReader regular(path,false),preview(path,false);
        const auto display=FrameOutput{{256,144},{},true};
        regular.setFrameOutput(display); preview.setFrameOutput(display);
        preview.seek(0);
        const QList<int> times{0,30,61,73,137,311,489,600,745,812,930,952,955,955,975,1006,1167,1650,1840,1907,1433,1438,1556,1648,1721,33};
        for (const int time:times) {
            regular.seek(time); preview.movePreview(time);
            regular.readUntil(time+1,stop,true,-1,time);
            preview.readUntil(time+1,stop,true,-1,time);
            const auto reference=regular.frameAt(time);
            QVERIFY(!reference.isNull()); QCOMPARE(preview.frameAt(time),reference);
            QCOMPARE(preview.frameTime(),regular.frameTime());
        }
        // A paused seek and a short series of forward movements must
        // produce the same video and the same sound from all three tracks.
        ClipReader fresh(path,false),follow(path,false);
        fresh.seek(570);
        fresh.readUntil(571,stop,true,-1,570);
        follow.seek(0);
        for (const int at:{0,127,254,381,508,570}) {
            QVERIFY(follow.movePreview(at));
            follow.readUntil(at+1,stop,true,-1,at);
            QVERIFY(!follow.frameAt(at).isNull());
        }
        QCOMPARE(follow.frameAt(570),fresh.frameAt(570));
        fresh.readUntil(650,stop,false,610,570);
        follow.readUntil(650,stop,false,610,570);
        const auto tracks=defaultEdit(fresh.info()).tracks;
        QCOMPARE(tracks.size(),3);
        for (const auto& track:tracks) {
            std::vector<float> a(4800),b(4800);
            fresh.mix(570*48,2400,{track},a.data());
            follow.mix(570*48,2400,{track},b.data());
            float peak=0.f,gap=0.f;
            for (size_t i=0;i<a.size();++i) {
                peak=std::max(peak,std::abs(a[i]));
                gap=std::max(gap,std::abs(a[i]-b[i]));
            }
            QVERIFY(peak>.02f);
            QVERIFY2(gap<.002f,qPrintable(QString::number(gap)));
        }
        // Use a longer file so even a threaded decoder buffering B-frames
        // does not reach EOF and legitimately reset the preview early.
        const auto longPath=directory.filePath("Long.mp4");
        QVERIFY(sample(longPath));
        ClipReader drag(longPath,false);
        drag.seek(0);
        for (const int at:{0,250,500,750,1000,1250,1500,1600,1650,1800,1980}) {
            QCOMPARE(drag.movePreview(at),at<=1500);
            drag.readUntil(at+1,stop,true,-1,at);
            QVERIFY(!drag.frameAt(at).isNull());
        }
        QVERIFY(drag.movePreview(280)); // Rewind resets all decoders.
        QVERIFY(drag.movePreview(1720)); // Large movements do too.
    }
    void sourcePreviewSleeps() {
        QTemporaryDir directory; QVERIFY(directory.isValid());
        Index catalogue(directory.path());
        Art art(catalogue);
        struct State {
            std::atomic_int reads{0},live{0};
            std::atomic_bool overlap{false};
            QSemaphore waiting,release;
        };
        auto state=std::make_shared<State>();
        SourcePreview preview(art,[state](const QString& id,bool cursor) {
            if (++state->live!=1) state->overlap=true;
            ++state->reads;
            if (id=="slow") {
                state->waiting.release();
                state->release.tryAcquire(1,2200);
            }
            QImage frame(96,54,QImage::Format_RGB32);
            frame.fill(id=="slow"?Qt::red:cursor?Qt::blue:Qt::green);
            --state->live;
            return id=="lost"?QImage{}:frame;
        });
        QSignalSpy updates(&preview,&SourcePreview::changed);
        preview.observe(false,"still",true);
        QTest::qWait(250); QCOMPARE(state->reads.load(),0);
        preview.observe(true,"still",false);
        QTRY_COMPARE_WITH_TIMEOUT(updates.size(),1,1800);
        const auto first=preview.source();
        QVERIFY(!first.isEmpty());
        QCOMPARE(art.badges.value("monitor").pixelColor(4,4),QColor(Qt::green));
        QTRY_VERIFY_WITH_TIMEOUT(state->reads>=3,1800);
        QTest::qWait(75);
        QCOMPARE(updates.size(),1); QCOMPARE(first,preview.source());
        // Toggling the pointer changes the frame, even on the same display.
        preview.observe(true,"still",true);
        QTRY_VERIFY_WITH_TIMEOUT(!preview.source().isEmpty() && first!=preview.source(),1800);
        QCOMPARE(art.badges.value("monitor").pixelColor(4,4),QColor(Qt::blue));
        preview.observe(true,"slow",true);
        QTRY_VERIFY_WITH_TIMEOUT(state->waiting.available()>0,1200);
        state->waiting.acquire();
        QVERIFY(preview.source().isEmpty());
        const auto calls=state->reads.load();
        QTest::qWait(435);
        QCOMPARE(state->reads.load(),calls);
        preview.observe(false,"slow",true);
        const auto before=updates.size();
        state->release.release();
        QTRY_COMPARE_WITH_TIMEOUT(state->live.load(),0,1400);
        QTest::qWait(460);
        QCOMPARE(updates.size(),before);
        QCOMPARE(state->reads.load(),calls);
        QVERIFY(preview.source().isEmpty());
        // A slow frame cannot arrive under a new source's name, even if the
        // window goes back to the foreground before the read has finished.
        preview.observe(true,"slow",false);
        QTRY_VERIFY_WITH_TIMEOUT(state->waiting.available()>0,1200);
        preview.observe(false,"slow",false);
        preview.observe(true,"still",true);
        state->release.release();
        QTRY_VERIFY_WITH_TIMEOUT(!preview.source().isEmpty(),2000);
        QCOMPARE(updates.size(),before+1);
        QCOMPARE(art.badges.value("monitor").pixelColor(4,4),QColor(Qt::blue));
        QVERIFY(!state->overlap);
        preview.observe(true,"lost",true);
        QVERIFY(preview.source().isEmpty());
        const auto empty=updates.size();
        QTest::qWait(490); QCOMPARE(updates.size(),empty);
        preview.observe(true,{},false);
        const int stopped=state->reads.load();
        QTest::qWait(300);
        QCOMPARE(state->reads.load(),stopped);
        QVERIFY(!art.badges.contains("monitor"));
    }
    void idleMemory() {
#ifdef Q_OS_WIN
        QTemporaryDir directory; QVERIFY(directory.isValid());
        const auto configPath=directory.filePath("config"); ConfigStore store(configPath);
        auto config=AppConfig::defaults(); config.motion=3;
        config.libraryPath=directory.filePath("library"); QString error;
        QVERIFY(QDir().mkpath(config.libraryPath)); QVERIFY(store.save(config,error));
        const auto file=config.libraryPath+"/Lecture.mp4";
        QVERIFY(sample(file));
        Studio studio(configPath,true);
        QVERIFY(studio.initialize()); studio.show();
        auto& shelf=studio.clips(); auto& deck=studio.player();
        QSignalSpy cleaned(&studio,&Studio::memoryReclaimed);
        QTRY_COMPARE_WITH_TIMEOUT(shelf.count(),1,5000);
        shelf.select(file); QTRY_VERIFY_WITH_TIMEOUT(deck.ready(),3000);
        auto* const initial=deck.findChild<ClipPlayer*>(); QVERIFY(initial);
        shelf.clear(); QTest::qWait(160);
        shelf.select(file); QTest::qWait(80);
        QCOMPARE(deck.findChild<ClipPlayer*>(),initial);
        deck.toggle();
        QTRY_VERIFY_WITH_TIMEOUT(deck.playing(),1500);
        emit deck.resourcesReleased(); // A queued notification from the previous source.
        QTest::qWait(950); QVERIFY(!deck.idleForCleanup());
        QCOMPARE(cleaned.count(),0);
        shelf.clear();
        QTRY_VERIFY_WITH_TIMEOUT(deck.idleForCleanup(),3800);
        QTRY_COMPARE_WITH_TIMEOUT(cleaned.count(),1,4000);
        QVERIFY(cleaned.at(0).at(0).toBool());
        auto* rest=studio.findChild<QTimer*>("memoryRest");
        QVERIFY(rest && rest->isSingleShot());
        // The last close in a rapid series still deserves one opportunity
        // after the cooldown. No timer should run indefinitely at rest.
        QSignalSpy deadlines(rest,&QTimer::timeout);
        emit deck.resourcesReleased();
        QTRY_COMPARE_WITH_TIMEOUT(deadlines.count(),1,2200);
        QCOMPARE(cleaned.count(),1);
        QVERIFY(rest->isActive());
        QTRY_COMPARE_WITH_TIMEOUT(cleaned.count(),2,4900);
        QVERIFY(cleaned.at(1).at(0).toBool());
        QCOMPARE(deadlines.count(),2);
        QVERIFY(!rest->isActive());
        // A new playback must cancel the deferred pass, including during
        // the continuous stream of frames from the scene graph.
        emit deck.resourcesReleased();
        QTRY_COMPARE_WITH_TIMEOUT(deadlines.count(),3,2200);
        QVERIFY(rest->isActive());
        shelf.select(file); QTRY_VERIFY_WITH_TIMEOUT(deck.ready(),3000);
        QVERIFY(deck.hasFrame()); QVERIFY(!deck.idleForCleanup());
        deck.toggle();
        QTRY_VERIFY_WITH_TIMEOUT(deck.playing(),1500);
        QTRY_VERIFY_WITH_TIMEOUT(!rest->isActive(),1200);
        QTest::qWait(350); QCOMPARE(cleaned.count(),2);
        healthy(studio);
#endif
    }
    void parkedPreview() {
        QTemporaryDir directory; QVERIFY(directory.isValid());
        const auto file=directory.filePath("Playback.mp4");
        QVERIFY(sample(file));
        ClipPlayer player(nullptr,false);
        QSignalSpy released(&player,&ClipPlayer::decoderReleased);
        player.useSceneClock(210);
        player.setPresentation(QSize(640,360),true);
        player.load(file,1320);
        const auto idle=[&] {
            auto state=player.snapshot();
            return state.parked && state.loaded && !state.loading && !state.playing && !state.image.isNull();
        };
        QTRY_VERIFY_WITH_TIMEOUT(idle(),4500);
        QTRY_COMPARE_WITH_TIMEOUT(released.count(),1,800);
        const auto still=player.snapshot();
        QCOMPARE(still.positionMs,1320);
        // Crossing Play only primes a still reader once. No sound, no new
        // image, no extra timer or recurring work while hovering.
        QSignalSpy updates(&player,&ClipPlayer::changed);
        QVERIFY(player.prepareResume());
        QVERIFY(!player.prepareResume());
        QVERIFY(!player.snapshot().loading);
        QTRY_VERIFY_WITH_TIMEOUT(idle(),3000);
        QCOMPARE(player.snapshot().positionMs,still.positionMs);
        QCOMPARE(player.snapshot().image.cacheKey(),still.image.cacheKey());
        QCOMPARE(updates.size(),0);
        // The latest command wins even if it races the speculative open.
        QVERIFY(player.prepareResume());
        player.seek(5030); player.seek(2450);
        QTRY_VERIFY_WITH_TIMEOUT(idle() && player.snapshot().positionMs==2450,3000);
        auto current=player.snapshot();
        QVERIFY(current.image.cacheKey()!=still.image.cacheKey());
        QCOMPARE(current.imageMs,2440);
        player.step(-1);
        QTRY_VERIFY_WITH_TIMEOUT(idle() && player.snapshot().positionMs<2440,3000);
        const auto stepped=player.snapshot().positionMs;
        player.setPresentation(QSize(320,180),true);
        QTRY_VERIFY_WITH_TIMEOUT(idle() && player.snapshot().image.width()==320,3000);
        QCOMPARE(player.snapshot().positionMs,stepped);
        player.setSpeed(.5);
        QVERIFY(player.prepareResume());
        player.setPlaying(true);
        QTRY_VERIFY_WITH_TIMEOUT(player.snapshot().positionMs>stepped+160,3500);
        QVERIFY(!player.snapshot().parked); QVERIFY(player.snapshot().playing);
        player.setPlaying(false);
        QTRY_VERIFY_WITH_TIMEOUT(idle(),3000);
        const auto paused=player.snapshot();
        QTest::qWait(440);
        QCOMPARE(player.snapshot().positionMs,paused.positionMs);
        QCOMPARE(player.snapshot().image.cacheKey(),paused.image.cacheKey());
        auto edit=defaultEdit(paused.info);
        edit.startMs=9000; edit.endMs=15000;
        player.setEdit(edit);
        QTRY_VERIFY_WITH_TIMEOUT(idle() && player.snapshot().positionMs==9000,3000);
        // No open file handle should be left. A missing original should never
        // continue at the old timestamp in a replacement file.
        QVERIFY(QFile::rename(file,directory.filePath("Moved.mp4")));
        player.setPlaying(true);
        QTRY_VERIFY_WITH_TIMEOUT(!player.snapshot().error.isEmpty(),3000);
        QVERIFY(!player.snapshot().playing);
        player.close(); QVERIFY(player.idle());
    }
    void editorSeeks() {
        QTemporaryDir directory; QVERIFY(directory.isValid());
        const auto store=directory.filePath("settings");
        auto config=AppConfig::defaults(); config.motion=3;
        config.libraryPath=directory.filePath("collection");
        QString error; QVERIFY(ConfigStore(store).save(config,error));
        QVERIFY(QDir().mkpath(config.libraryPath)); QVERIFY(sample(config.libraryPath+"/Lecture.mp4",true));
        Studio studio(store,true);
        QVERIFY(studio.initialize());
        studio.show();
        auto* const scene=visual(studio.rootObject(),"scene"); QVERIFY(scene);
        auto& shelf=studio.clips(); auto& deck=studio.player();
        QTRY_COMPARE_WITH_TIMEOUT(shelf.count(),1,5000);
        shelf.select(shelf.at(0)->path());
        QTRY_VERIFY_WITH_TIMEOUT(deck.ready() && !deck.seeking(),5000);
        // No filmstrip in the library. Going back over an area just seen
        // during playback should still give immediate, bounded feedback.
        deck.toggle();
        QTRY_VERIFY_WITH_TIMEOUT(deck.position()>380,3000);
        deck.pause();
        QTRY_VERIFY_WITH_TIMEOUT(!deck.seeking(),3000);
        const auto played=deck.position();
        deck.seek(played-10); deck.seek(played-170);
        QVERIFY(deck.showingSample());
        deck.finishSeek();
        QTRY_VERIFY_WITH_TIMEOUT(!deck.seeking() && !deck.showingSample(),3000);
        QCOMPARE(deck.position(),played-170);
        deck.seek(0); deck.seek(1900);
        QVERIFY(!deck.showingSample());
        QSignalSpy samples(&deck,&Playback::samplesChanged);
        scene->setProperty("page",3);
        QTRY_VERIFY_WITH_TIMEOUT(samples.size()>=4 && !deck.seeking(),5000);
        auto* strip=visual(scene,"editorScrub"); QVERIFY(strip);
        // This two-second, 15 fps source has five frames per tick. The ruler,
        // frame-step counter and cut boundaries must all use the same units.
        auto* tick=visual(scene,"editorTick1"); QVERIFY(tick);
        QCOMPARE(tick->property("text").toString(),QString("00:00.05"));
        auto* editor=visual(scene,"editor"); QVERIFY(editor);
        auto* counter=visual(scene,"editorClock"); QVERIFY(counter);
        const auto clockText=[&](qint64 ms) {
            QVariant result;
            if (!QMetaObject::invokeMethod(editor,"tc",Q_RETURN_ARG(QVariant,result),
                                           Q_ARG(QVariant,QVariant(ms)))) return QString();
            return result.toString();
        };
        QCOMPARE(counter->property("text").toString(),clockText(deck.position()));
        QCOMPARE(clockText(133),QString("00:00.02"));
        QCOMPARE(clockText(999),QString("00:00.14"));
        QCOMPARE(clockText(1000),QString("00:01.00"));
        QCOMPARE(clockText(3600133),QString("01:00:00.02"));
        const auto point=[&](double ratio){return strip->mapToScene({ratio*strip->width(),16}).toPoint();};
        QTest::mousePress(&studio,Qt::LeftButton,Qt::NoModifier,point(.73));
        QTest::mouseMove(&studio,point(.53),5);
        QTest::mouseMove(&studio,point(.28),5);
        const auto released=deck.position();
        QVERIFY(qAbs(released-.28*deck.duration())<5);
        QVERIFY(deck.showingSample());
        QTest::mouseRelease(&studio,Qt::LeftButton,Qt::NoModifier,point(.28));
        QTRY_VERIFY_WITH_TIMEOUT(!deck.seeking() && !deck.showingSample(),3000);
        QCOMPARE(deck.position(),released);
        const auto frame=deck.frame();
        // Missing release, then immediate playback during the next drag.
        deck.seek(1450); deck.seek(released);
        QVERIFY(deck.showingSample());
        QTRY_VERIFY_WITH_TIMEOUT(!deck.seeking() && !deck.showingSample(),3000);
        QCOMPARE(deck.position(),released); QCOMPARE(deck.frame(),frame);
        deck.seek(1730); deck.seek(850); deck.toggle();
        QTRY_VERIFY_WITH_TIMEOUT(deck.playing() && !deck.showingSample() && deck.position()>880,2000);
        QVERIFY(deck.position()<1500);
        deck.pause();
        QTRY_VERIFY_WITH_TIMEOUT(!deck.seeking(),3000);
        deck.seek(1230); deck.seek(930);
        scene->setProperty("page",0);
        QTRY_VERIFY_WITH_TIMEOUT(!deck.seeking() && !deck.showingSample(),3000);
        QCOMPARE(deck.position(),930);
        QVERIFY(!deck.playing());
        healthy(studio);
    }
    void annotationClose() {
        QTemporaryDir directory; QVERIFY(directory.isValid());
        const auto session=directory.filePath("session");
        auto config=AppConfig::defaults(); config.motion=3; config.permanentDelete=true;
        config.libraryPath=directory.filePath("media");
        const auto folder=screenshotsDirectory(config.libraryPath)+"/Images";
        QVERIFY(QDir().mkpath(folder));
        QString error; ConfigStore store(session);
        QVERIFY2(store.save(config,error),qPrintable(error));
        const auto file=folder+"/Capture.png";
        for (const bool inFlight:{true,false}) {
            QImage photo(1024,720,QImage::Format_RGB32); photo.fill(Qt::green);
            QVERIFY(photo.save(file));
            {
                Studio studio(session,true);
                QVERIFY(studio.initialize());
                QTRY_VERIFY_WITH_TIMEOUT(studio.shots().item(file),5000);
                PenLayer pen; pen.setOriginal(photo.size()); pen.setCrop({30,35,170,95});
                studio.saveAnnotation(&pen,file,studio.shots().item(file)->key,false);
                if (inFlight) QVERIFY(pen.saving());
                else QTRY_COMPARE_WITH_TIMEOUT(studio.pendingOriginals(),1,5000);
            }
            QCOMPARE(QImageReader(file).size(),QSize(170,95));
            QCOMPARE(QDir(folder).entryList(QDir::Files|QDir::Hidden).size(),1);
        }
    }
    void annotationReplacement() {
        QTemporaryDir directory; QVERIFY(directory.isValid());
        const auto session=directory.filePath("session");
        auto config=AppConfig::defaults();
        config.motion=3;
        config.libraryPath=directory.filePath("media");
        config.permanentDelete=true;
        const auto folder=screenshotsDirectory(config.libraryPath)+"/Images";
        QVERIFY(QDir().mkpath(folder));
        const auto a=folder+"/A.bmp",b=folder+"/B.png",c=folder+"/C.png";
        QImage photo(320,180,QImage::Format_RGB32); photo.fill(Qt::blue);
        for (const auto& file:{a,b,c}) QVERIFY(photo.save(file));
        QString error; ConfigStore store(session);
        QVERIFY2(store.save(config,error),qPrintable(error));
        // Simulate an unavailable Recycle Bin. No user files or OS trash are used.
        Studio studio(session,true,[](const QString&,QString& issue){issue="Unavailable";return false;});
        QVERIFY(studio.initialize()); studio.show();
        auto* const scene=visual(studio.rootObject(),"scene"); QVERIFY(scene);
        scene->setProperty("page",2);
        auto& shelf=studio.shots(); QTRY_COMPARE_WITH_TIMEOUT(shelf.count(),3,5000);
        shelf.select(a);
        QTRY_VERIFY_WITH_TIMEOUT(!shelf.item(a)->details()["thumbnail"].toString().isEmpty(),3000);
        const auto previous=shelf.item(a)->details();
        const auto key=shelf.item(a)->key;
        PenLayer drawing; drawing.setOriginal(photo.size()); drawing.setWidth(320); drawing.setHeight(180);
        drawing.start({0,90},0,Qt::red,24); drawing.draw({319,90});
        studio.protect({a},true);
        studio.saveAnnotation(&drawing,a,key,false);
        QVERIFY(!drawing.saving()); QVERIFY(!studio.pendingTrash());
        QCOMPARE(QImage(a).pixelColor(120,90),QColor(Qt::blue));
        QSignalSpy copied(&studio,&Studio::copyScreenshot);
        studio.saveAnnotation(&drawing,a,key,true);
        QTRY_COMPARE_WITH_TIMEOUT(copied.size(),1,3000);
        QCOMPARE(copied.first().first().value<QImage>().pixelColor(120,90),QColor(Qt::red));
        QCOMPARE(QImage(a).pixelColor(120,90),QColor(Qt::blue));
        studio.protect({a},false);
        studio.saveAnnotation(&drawing,a,key,false);
        QTRY_COMPARE_WITH_TIMEOUT(studio.pendingOriginals(),1,4000);
        QCOMPARE(QImage(a).pixelColor(120,90),QColor(Qt::red));
        QCOMPARE(ThumbnailCache::keyFor(a),key); // identical size and date
        QCOMPARE(shelf.count(),3);
        QTRY_VERIFY_WITH_TIMEOUT(!shelf.item(a)->details()["thumbnail"].toString().isEmpty() &&
                                 shelf.item(a)->details()["thumbnail"]!=previous["thumbnail"],3000);
        QVERIFY(shelf.item(a)->details()["imageUrl"]!=previous["imageUrl"]);
        PenLayer crop; crop.setOriginal(photo.size()); crop.setCrop({30,35,170,95});
        studio.saveAnnotation(&crop,a,key,false);
        QTRY_COMPARE_WITH_TIMEOUT(studio.pendingOriginals(),2,3000);
        QCOMPARE(QImageReader(a).size(),QSize(170,95));
        studio.saveAnnotation(&crop,b,shelf.item(b)->key,false);
        QTRY_COMPARE_WITH_TIMEOUT(studio.pendingOriginals(),3,3000);
        QCOMPARE(QImageReader(b).size(),QSize(170,95));
        studio.trashFiles({c},true);
        QCOMPARE(studio.pendingTrash(),4);
        QVERIFY(press(studio,"undo-delete"));
        QTRY_VERIFY_WITH_TIMEOUT(!studio.pendingTrash() && !studio.filesBusy(),4000);
        QCOMPARE(QImage(a).size(),photo.size());
        QCOMPARE(QImage(a).pixelColor(120,90),QColor(Qt::blue));
        QCOMPARE(QImage(b),photo);
        QVERIFY(QFileInfo::exists(c));
        QTRY_COMPARE_WITH_TIMEOUT(shelf.item(b)->key,ThumbnailCache::keyFor(b),3000);
        // Leaving the editor is not an implicit undo. Expiry clears the hidden
        // backup, keeping the replacement, its metadata and the other shots.
        shelf.select(b); scene->setProperty("page",4);
        auto* pen=qobject_cast<PenLayer*>(visual(scene,"annotations")); QVERIFY(pen);
        QTRY_COMPARE_WITH_TIMEOUT(pen->original(),photo.size(),3000);
        pen->setCrop({10,10,200,100});
        QVERIFY(press(studio,"save-annotation"));
        QTRY_COMPARE_WITH_TIMEOUT(scene->property("page").toInt(),2,5000);
        QCOMPARE(studio.pendingTrash(),1);
        studio.cancelSelectionTrash();
        QCOMPARE(studio.pendingOriginals(),1);
        QCOMPARE(QImageReader(b).size(),QSize(200,100));
        QTRY_VERIFY_WITH_TIMEOUT(!studio.pendingTrash() && !studio.filesBusy(),7000);
        QCOMPARE(QImageReader(b).size(),QSize(200,100));
        QCOMPARE(QDir(folder).entryList(QDir::Files|QDir::Hidden).size(),3);
        // A failed move to the bin must never fall back to permanent deletion.
        studio.preferences()->set("permanentDelete",false);
        QVERIFY(studio.saveConfig(false));
        studio.saveAnnotation(&crop,c,shelf.item(c)->key,false);
        QTRY_VERIFY_WITH_TIMEOUT(!crop.saving(),3000);
        QVERIFY(!studio.pendingTrash()); QCOMPARE(QImage(c),photo);
        QCOMPARE(QDir(folder).entryList(QDir::Files|QDir::Hidden).size(),3);
        // Never overwrite an external change made while editing.
        const auto stale=shelf.item(c)->key;
        QImage different(63,40,QImage::Format_RGB32); different.fill(Qt::green);
        QVERIFY(different.save(c));
        studio.saveAnnotation(&crop,c,stale,false);
        QTRY_VERIFY_WITH_TIMEOUT(!crop.saving(),3000);
        QCOMPARE(QImage(c),different);
        healthy(studio);
    }
    void annotationAndRegion() {
        QTemporaryDir directory; QVERIFY(directory.isValid());
        const auto configPath=directory.filePath("config"); ConfigStore store(configPath);
        auto config=AppConfig::defaults(); config.motion=3;
        config.libraryPath=directory.filePath("collection");
        config.screenshotSound=false; config.clipSavedNotification=false;
        const auto folder=screenshotsDirectory(config.libraryPath)+"/Course";
        QVERIFY(QDir().mkpath(folder));
        QString error; QVERIFY2(store.save(config,error),qPrintable(error));
        QImage photo(960,540,QImage::Format_RGB32); photo.fill(QColor("#16384e"));
        const auto original=folder+"/Première image.png";
        QVERIFY(photo.save(original));
        QFile dated(original);
        QVERIFY(dated.open(QIODevice::ReadWrite));
        QVERIFY(dated.setFileTime(QDateTime::currentDateTime().addDays(-16),QFileDevice::FileModificationTime));
        dated.close();
        const auto captured=QFileInfo(original).lastModified();
        const auto recycled=directory.filePath("recycled.png");
        const auto toBin=[=](const QString& path,QString&){return path==original && QFile::rename(path,recycled);};
        {
            Index index(configPath);
            QVERIFY(index.labels.setGame(original,"Mon classement",error));
            QVERIFY(index.labels.setFavorites({original},true,error));
        }
        const auto demo=qEnvironmentVariableIntValue("CLIPSAPP_STUDIO_DEMO")==1;
        const auto output=QCoreApplication::applicationDirPath()+"/ui-previews";
        if (demo) QVERIFY(QDir().mkpath(output));
        Studio studio(configPath,true,toBin);
        QVERIFY(studio.initialize()); studio.show();
        auto* const scene=visual(studio.rootObject(),"scene"); QVERIFY(scene);
        auto& shelf=studio.shots(); QTRY_COMPARE_WITH_TIMEOUT(shelf.count(),1,5000);
        scene->setProperty("page",2);
        QTRY_VERIFY_WITH_TIMEOUT(shelf.single(),1200);
        scene->setProperty("page",4);
        auto* annotation=visual(scene,"annotation"); QVERIFY(annotation);
        auto* pen=qobject_cast<PenLayer*>(visual(scene,"annotations")); QVERIFY(pen);
        QTRY_COMPARE_WITH_TIMEOUT(pen->original(),photo.size(),3000);
        QVERIFY(!pen->changedImage());
        QTest::qWait(220);
        QVERIFY(!studio.grabWindow().isNull());
        const auto start=pen->mapToScene({pen->width()*.28,pen->height()*.25}).toPoint();
        const auto end=pen->mapToScene({pen->width()*.66,pen->height()*.73}).toPoint();
        QTest::mousePress(&studio,Qt::LeftButton,Qt::NoModifier,start);
        QTest::mouseMove(&studio,end,32);
        QTest::mouseRelease(&studio,Qt::LeftButton,Qt::NoModifier,end);
        QVERIFY(pen->canUndo()); QVERIFY(pen->changedImage());
        pen->undo(); QVERIFY(!pen->changedImage()); QVERIFY(pen->canRedo());
        pen->redo(); QVERIFY(pen->changedImage());
        pen->setCrop({100,60,650,380});
        QCOMPARE(pen->crop(),QRect(100,60,650,380));
        pen->undo(); QCOMPARE(pen->crop(),photo.rect()); pen->redo();
        if (demo) {
            annotation->setProperty("mode",2);
            QTest::qWait(121);
            QVERIFY(studio.grabWindow().save(output+"/qml-annotated.png"));
        }
        // Select backwards on a 150% display. Only synthetic pixels are used.
        QImage source(1920,1080,QImage::Format_RGB32); source.fill(QColor("#224457"));
        if (demo) {
            QImage background(QCoreApplication::applicationDirPath()+"/fixtures/1.jpg");
            if (!background.isNull()) source=background.scaled(source.size());
        }
        source.setDevicePixelRatio(1.5);
        QSignalSpy copied(&studio,&Studio::copyScreenshot);
        auto* window=studio.chooseRegion(source,"Second jeu",studio.screen());
        QVERIFY(window && window->rootObject()); QCOMPARE(window->size(),QSize(1280,720));
        QVERIFY(!window->grabWindow().isNull());
        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,QPoint(980,540));
        QTest::mouseMove(window,QPoint(200,100),45);
        QCOMPARE(window->rootObject()->property("area").toRectF(),QRectF(200,100,780,440));
        QCOMPARE(window->rootObject()->property("cropWidth").toInt(),1170);
        QCOMPARE(window->rootObject()->property("cropHeight").toInt(),660);
        if (demo) QVERIFY(window->grabWindow().save(output+"/qml-region-150.png"));
        QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,QPoint(200,100));
        QTRY_COMPARE_WITH_TIMEOUT(shelf.count(),2,7000);
        QVERIFY(shelf.single()); const auto next=shelf.single()->path();
        QVERIFY(original!=next); QCOMPARE(QImageReader(next).size(),QSize(1170,660));
        QCOMPARE(QImage(next).pixelColor(12,21),source.pixelColor(312,171));
        QCOMPARE(copied.size(),1);
        const auto copiedPixels=copied.first().first().value<QImage>();
        QCOMPARE(copiedPixels.size(),QSize(1170,660));
        QCOMPARE(copiedPixels.pixelColor(12,21),source.pixelColor(312,171));
        QCOMPARE(annotation->property("originalPath").toString(),original);
        QVERIFY(pen->changedImage()); QCOMPARE(pen->crop(),QRect(100,60,650,380));
        QCOMPARE(scene->property("page").toInt(),4);
        QVERIFY(press(studio,"save-annotation"));
        QTRY_COMPARE_WITH_TIMEOUT(scene->property("page").toInt(),2,5000);
        QVERIFY(!scene->property("modal").toBool());
        QTRY_VERIFY_WITH_TIMEOUT(shelf.single() && shelf.single()->path()==original,5000);
        QCOMPARE(shelf.count(),2);
        QCOMPARE(shelf.single()->game,QString("Mon classement"));
        QVERIFY(shelf.single()->favorite);
        QTRY_COMPARE_WITH_TIMEOUT(shelf.single()->details().value("width").toInt(),650,3000);
        QCOMPARE(shelf.single()->details().value("height").toInt(),380);
        QCOMPARE(QFileInfo(original).lastModified(),captured);
        QCOMPARE(studio.pendingTrash(),0);
        QCOMPARE(QImage(recycled),photo);
        const QImage saved(original); QCOMPARE(saved.size(),QSize(650,380));
        QCOMPARE(QImageReader(next).size(),QSize(1170,660));
        QCOMPARE(saved.pixelColor(0,0),photo.pixelColor(100,60));
        int drawn=0;
        for (int y=0;y<saved.height();++y) for (int x=0;x<saved.width();++x)
            if (saved.pixelColor(x,y).red()>190) ++drawn;
        QVERIFY(drawn>200);
        // Cancelling and right-clicking must not leave a file or a live overlay.
        for (const bool escape: {true,false}) {
            QPointer<QQuickView> cancel=studio.chooseRegion(source,"Autre",studio.screen());
            QVERIFY(cancel && cancel->rootObject()); QVERIFY(!cancel->grabWindow().isNull());
            if (escape) QTest::keyClick(cancel.data(),Qt::Key_Escape);
            else QTest::mouseClick(cancel.data(),Qt::RightButton,Qt::NoModifier,QPoint(130,100));
            QTRY_VERIFY2_WITH_TIMEOUT(!cancel || !cancel->isVisible(),escape?"Escape did not close the region":"Right click did not close the region",650);
            QTRY_VERIFY_WITH_TIMEOUT(!cancel,1200);
        }
        if (demo) {
            // Match the exact logical viewport and the forward drag of I14
            // in addition to the reverse 150% case that verifies PNG pixels.
            const QImage temple(":/temple.jpg");
            QVERIFY(!temple.isNull());
            const auto background=temple.scaled(1600,1000,Qt::KeepAspectRatioByExpanding,Qt::SmoothTransformation);
            const auto screen=background.copy((background.width()-1600)/2,(background.height()-1000)/2,1600,1000);
            QPointer<QQuickView> exact=studio.chooseRegion(screen,"Essai",studio.screen());
            QVERIFY(exact && exact->rootObject());
            QCOMPARE(exact->size(),QSize(1600,1000));
            QVERIFY(!exact->grabWindow().isNull());
            QTest::mousePress(exact.data(),Qt::LeftButton,Qt::NoModifier,QPoint(559,125));
            QTest::mouseMove(exact.data(),QPoint(1251,836),45);
            QCOMPARE(exact->rootObject()->property("cropWidth").toInt(),692);
            QCOMPARE(exact->rootObject()->property("cropHeight").toInt(),711);
            QVERIFY(exact->grabWindow().save(output+"/qml-region.png"));
            QTest::keyClick(exact.data(),Qt::Key_Escape);
            QTRY_VERIFY_WITH_TIMEOUT(!exact,1200);
        }
        QCOMPARE(shelf.count(),2);
        QCOMPARE(copied.size(),1);
        // External notification window shares the studio theme and is never
        // raised or shown over the actual desktop by this test.
        QQuickView alert(studio.engine(),nullptr);
        alert.setFlags(Qt::Tool|Qt::FramelessWindowHint|Qt::WindowDoesNotAcceptFocus|Qt::WindowTransparentForInput);
        alert.setPosition(-28000,-28000); alert.setColor(Qt::transparent);
        alert.setSource(QUrl("qrc:/Studio/Alert.qml")); QVERIFY(alert.rootObject());
        alert.rootObject()->setProperty("heading","Clip sauvegardé");
        alert.rootObject()->setProperty("body","Nova Strike   ·   30 s   ·   90 Mo");
        alert.show(); QTest::qWait(180); QCOMPARE(alert.size(),QSize(404,112));
        if (demo) QVERIFY(alert.grabWindow().save(output+"/qml-alert.png"));
        healthy(studio);
    }
    void recordAndReplay() {
#ifdef Q_OS_WIN
        QTemporaryDir root; QVERIFY(root.isValid());
        const auto directory=root.filePath("session");
        auto config=AppConfig::defaults();
        config.libraryPath=root.filePath("library"); QVERIFY(QDir().mkpath(config.libraryPath));
        auto& profile=*config.activeProfile();
        profile.video.targetId="synthetic";
        const bool memory=qEnvironmentVariableIsSet("CLIPSAPP_QA_BUFFER");
        const bool pattern=qgetenv("CLIPSAPP_QA_BUFFER")=="nvenc";
        const bool minute=qgetenv("CLIPSAPP_QA_BUFFER")=="clock";
        if (memory) {
            profile.replay.storage="memory";
            profile.replay.durationSeconds=(pattern || minute)?60:15;
        }
        profile.video.fps=pattern?60:30;
        if (pattern) {
            profile.replay.memoryLimitMiB=2048;
            profile.video.width=2560; profile.video.height=1440;
            profile.video.encoder="nvenc"; profile.video.codec="h264";
            profile.video.effort="fast"; profile.video.preset="high";
            applyQualityPreset(profile.video);
            QCOMPARE(profile.video.bitrateMbps,55);
        }
        profile.detectGame=false;
        profile.gameName="Essai";
        for (auto& source:profile.sources) { source.enabled=true; source.targetId="synthetic"; }
        config.clipSavedSound=config.clipSavedNotification=config.recordSound=config.stopSound=false;
        QString error; QVERIFY2(ConfigStore(directory).save(config,error),qPrintable(error));
        // Only generated frames and synthetic tracks. Avoid a second capture of
        // the desktop and leave all registered Win32 hotkeys to the real app.
        Studio studio(directory,true,{},[memory,pattern,minute](RecordingProfile p){
            if (p.video.targetId!="synthetic") return std::shared_ptr<CaptureBackend>{};
            if (pattern) return createPatternBackend(p,2);
            const bool hd=memory && !minute;
            p.video.width=hd?1280:384; p.video.height=hd?720:216; p.video.preset.clear(); p.video.bitrateMbps=hd?12:5;
            return createSyntheticCaptureBackend(p);
        });
        if (memory) {
            studio.setFlag(Qt::WindowTransparentForInput);
            studio.setPosition(studio.screen()->availableGeometry().topLeft()-QPoint(studio.width()-2,studio.height()-2));
        }
        QVERIFY(studio.initialize());
        studio.show();
        QTRY_VERIFY_WITH_TIMEOUT(studio.clips().loaded(),3000);
        if (memory) QTRY_VERIFY_WITH_TIMEOUT(studio.isExposed(),2000);
        auto* const scene=visual(studio.rootObject(),"scene"); QVERIFY(scene);
        auto* const save=visual(scene,"save-clip"); QVERIFY(save);
        auto* const replay=visual(scene,"replay"); QVERIFY(replay);
        auto* const record=visual(scene,"record"); QVERIFY(record);
        QSignalSpy written(&studio,&Studio::replaySaved);
        if (memory) {
            // Profile with generated video/audio only. Compare the process with
            // the actual encoded packet count, never with the configured limit.
            QuickMetrics::settle(1500);
            QuickMetrics::memory("before-replay");
            QVERIFY(!studio.memoryUsage()["active"].toBool());
            QSignalSpy cleaned(&studio,&Studio::memoryReclaimed);
            const auto samples=pattern?QList<int>{3,15,30,45,60,66,78}:
                               minute?QList<int>{3,30,58,66}:QList<int>{3,9,17,25,33};
            for (int cycle=0;cycle<(pattern||minute?1:3);++cycle) {
                QVERIFY(press(studio,"replay"));
                QTRY_VERIFY_WITH_TIMEOUT(save->property("keyboard").toBool(),6000);
                QElapsedTimer clock; clock.start();
                for (int seconds : samples) {
                    if (cycle && seconds>17) break;
                    if (minute && seconds==66) {
                        int full=0, polls=0;
                        while (clock.elapsed()<66000) {
                            QTest::qWait(70);
                            const auto state=studio.capture();
                            QVERIFY(state["active"].toBool());
                            QCOMPARE(state["capacity"].toString(),QString("01:00"));
                            QVERIFY(state["elapsed"].toString()<=QString("01:00"));
                            if (state["elapsed"].toString()=="01:00") ++full;
                            ++polls;
                        }
                        qInfo()<<"Capacity checks over last 8 s"<<polls<<"at 01:00"<<full;
                        QVERIFY(full>0);
                    } else QuickMetrics::settle(std::max(1,seconds*1000-int(clock.elapsed())));
                    const auto name=QString("replay-%1-%2s").arg(cycle).arg(seconds);
                    const auto status=studio.capture();
                    QVERIFY(status["active"].toBool());
                    QVERIFY(status["bytes"].toLongLong()>0);
                    QVERIFY(status["elapsed"].toString()<=status["capacity"].toString());
                    const auto sample=studio.memoryUsage();
                    QVERIFY(sample["active"].toBool()); QVERIFY(!sample["disk"].toBool());
                    QVERIFY(sample["buffer"].toLongLong()>0);
                    QVERIFY(cleaned.isEmpty());
                    if (pattern) {
                        QVERIFY(status["encoder"].toString().contains("nvenc",Qt::CaseInsensitive));
                        qInfo().noquote()<<"LOSS"<<name<<status["lost"].toDouble();
                    }
                    qInfo().noquote()<<"BUFFER"<<name<<status["elapsed"].toString()<<status["bytes"].toLongLong()
                                     <<"bytes"<<status["encoder"].toString()<<"fps"<<status["fps"].toDouble();
                    QuickMetrics::memory(name);
                }
                QVERIFY(press(studio,"replay"));
                QTRY_VERIFY_WITH_TIMEOUT(!studio.capture()["busy"].toBool(),5000);
                QuickMetrics::settle(2100);
                QuickMetrics::memory("stop-"+QString::number(cycle));
                const auto stopped=studio.memoryUsage();
                QVERIFY(!stopped["active"].toBool()); QCOMPARE(stopped["buffer"].toLongLong(),0LL);
                qInfo()<<"IDLE AFTER CAPTURE"<<cycle<<"reclamations"<<cleaned.count();
                cleaned.clear();
                QCOMPARE(studio.clips().count(),0);
            }
            healthy(studio);
            return;
        }
        QVERIFY(!save->property("keyboard").toBool());
        QVERIFY(press(studio,"save-clip"));
        QVERIFY(!studio.capture()["busy"].toBool());
        QVERIFY(press(studio,"replay"));
        QVERIFY(replay->property("running").toBool());
        QVERIFY(!save->property("keyboard").toBool());
        QTRY_VERIFY_WITH_TIMEOUT(save->property("keyboard").toBool(),6000);
        QVERIFY(!record->property("running").toBool());
        scene->setProperty("page",6);
        for (const int section:{0,1,2}) {
            scene->setProperty("detail",section);
            QTest::qWait(410);
            auto* notice=visual(scene,"settings-lock");
            QCOMPARE(bool(notice),section<2);
            if (section<2) {
                auto* reason=visual(scene,"lock-reason"); QVERIFY(reason);
                auto* arrow=visual(scene,"lock-arrow"); QVERIFY(arrow);
                QVERIFY(std::abs(centre(arrow).x()-replay->mapToScene(QPointF(80,27)).x())<3);
                QVERIFY(reason->property("text").toString().contains("Replay actif"));
                const auto shot=QCoreApplication::applicationDirPath()+"/ui-previews/qml-v1-lock-"+QString::number(section)+".png";
                QVERIFY(QDir().mkpath(QFileInfo(shot).path()));
                QVERIFY(studio.grabWindow().save(shot));
            }
        }
        scene->setProperty("page",0);
        QTest::qWait(410);
        QVERIFY(press(studio,"record"));
        QTRY_VERIFY_WITH_TIMEOUT(record->property("running").toBool(),3500);
        QTRY_VERIFY_WITH_TIMEOUT(studio.capture()["recordClock"].toString()!="00:00",6000);
        QTRY_VERIFY_WITH_TIMEOUT(studio.performance()["valid"].toBool(),4000);
        QVERIFY(press(studio,"save-clip"));
        QTRY_COMPARE_WITH_TIMEOUT(written.size(),1,5000);
        QVERIFY(replay->property("saved").toBool());
        QVERIFY(replay->property("running").toBool());
        QVERIFY(record->property("running").toBool());
        QTRY_COMPARE_WITH_TIMEOUT(studio.clips().count(),1,5000);
        const auto clip=studio.clips().at(0)->path();
        QVERIFY(isInside(clip,config.libraryPath));
        QVERIFY(press(studio,"replay"));
        QVERIFY(!replay->property("running").toBool());
        QVERIFY(!save->property("keyboard").toBool());
        QVERIFY(record->property("running").toBool());
        QVERIFY(press(studio,"record"));
        QTRY_VERIFY_WITH_TIMEOUT(!studio.capture()["busy"].toBool(),5000);
        QTRY_COMPARE_WITH_TIMEOUT(studio.clips().count(),2,5000);
        QVERIFY(!record->property("running").toBool());
        for (auto* item:studio.clips().all()) {
            QVERIFY(isInside(item->path(),config.libraryPath));
            QCOMPARE(item->game,QString("Essai"));
            ClipReader reader(item->path(),false);
            const auto info=reader.info();
            QCOMPARE(info.size,QSize(384,216));
            QVERIFY(info.durationMs>100);
            QCOMPARE(info.audio.size(),profile.tracks.size());
            std::atomic_bool stop{false};
            reader.readUntil(200,stop,true);
            QVERIFY(!reader.frameAt(50).isNull());
        }
        // The inverse order exercises a continuous recording without a replay
        // buffer. Turning the buffer on must keep the recording uninterrupted.
        QVERIFY(press(studio,"record"));
        QTRY_VERIFY_WITH_TIMEOUT(!studio.capture()["starting"].toBool() && record->property("running").toBool(),5000);
        QVERIFY(!save->property("keyboard").toBool());
        QVERIFY(press(studio,"replay"));
        QTRY_VERIFY_WITH_TIMEOUT(save->property("keyboard").toBool(),6000);
        QVERIFY(record->property("running").toBool());
        QVERIFY(press(studio,"record"));
        QTRY_COMPARE_WITH_TIMEOUT(studio.clips().count(),3,5000);
        QVERIFY(replay->property("running").toBool());
        QVERIFY(press(studio,"replay"));
        QTRY_VERIFY_WITH_TIMEOUT(!studio.capture()["busy"].toBool(),5000);
        healthy(studio);
#endif
    }
    void backgroundResults() {
        QTemporaryDir root; QVERIFY(root.isValid());
        const auto session=root.filePath("session");
        auto config=AppConfig::defaults(); config.motion=3;
        config.libraryPath=root.filePath("clips"); QVERIFY(QDir().mkpath(config.libraryPath));
        const auto path=config.libraryPath+"/Exemple.mp4";
        QVERIFY(sample(path,true));
        QString error; QVERIFY(ConfigStore(session).save(config,error));
        Studio studio(session,true); QVERIFY(studio.initialize()); studio.show();
        QTRY_COMPARE_WITH_TIMEOUT(studio.clips().count(),1,5000);
        auto* const scene=visual(studio.rootObject(),"scene"); QVERIFY(scene);
        auto& work=studio.operations();
        const auto output=QCoreApplication::applicationDirPath()+"/ui-previews";
        QVERIFY(QDir().mkpath(output));
        studio.clips().select(path);
        scene->setProperty("page",5);
        // From the compressor a single selection can also use a hosted link.
        QVERIFY(QMetaObject::invokeMethod(scene,"openShare",Q_ARG(QVariant,QVariant(QStringList{path}))));
        QTRY_VERIFY_WITH_TIMEOUT(visual(scene,"share-send") && visual(scene,"share-send")->property("available").toBool(),6000);
        QVERIFY(press(studio,"host-catbox"));
        QVERIFY(QMetaObject::invokeMethod(scene,"clear"));
        QCOMPARE(scene->property("page").toInt(),5);
        QVERIFY(work.store({path},2,true,0));
        scene->setProperty("page",2);
        QTRY_VERIFY_WITH_TIMEOUT(visual(scene,"storage-done"),25000);
        QVERIFY(!work.running());
        QCOMPARE(scene->property("page").toInt(),2);
        QCOMPARE(work.activity()["failed"].toInt(),0);
        QVERIFY(studio.grabWindow().save(output+"/qml-compression-background.png"));
        QVERIFY(press(studio,"storage-details"));
        QCOMPARE(scene->property("page").toInt(),5);
        QVERIFY(!scene->property("modal").toBool());
        QVERIFY(visual(scene,"compression-result"));
        work.finish();
        QVERIFY(work.share({path},20000000,"h264",true,false));
        scene->setProperty("page",26);
        QTRY_VERIFY_WITH_TIMEOUT(visual(scene,"result-dialog"),25000);
        QCOMPARE(scene->property("page").toInt(),26);
        QVERIFY2(work.result(0)["ok"].toBool(),qPrintable(work.result(0)["detail"].toString()));
        const auto temporary=work.result(0)["target"].toString();
        QVERIFY(QFileInfo::exists(temporary));
        QVERIFY(studio.grabWindow().save(output+"/qml-discord-background.png"));
        QVERIFY(QMetaObject::invokeMethod(scene,"clear"));
        QVERIFY(!QFileInfo::exists(temporary)); QVERIFY(QFileInfo::exists(path));
        healthy(studio);
    }
    void cancelCompression() {
        QTemporaryDir root; QVERIFY(root.isValid());
        const auto directory=root.filePath("session");
        auto config=AppConfig::defaults(); config.motion=3;
        config.libraryPath=root.filePath("clips"); QVERIFY(QDir().mkpath(config.libraryPath));
        const auto a=config.libraryPath+"/Premier.mp4", b=config.libraryPath+"/Suivant.mp4";
        QVERIFY(sample(a,true)); QVERIFY(QFile::copy(a,b));
        QString error; QVERIFY(ConfigStore(directory).save(config,error));
        Studio studio(directory,true); QVERIFY(studio.initialize()); studio.show();
        auto& shelf=studio.clips();
        QTRY_COMPARE_WITH_TIMEOUT(shelf.count(),2,4000);
        auto* const scene=visual(studio.rootObject(),"scene"); QVERIFY(scene);
        shelf.choose({b,a});
        scene->setProperty("page",5);
        auto* compressor=visual(scene,"compressor"); QVERIFY(compressor);
        compressor->setProperty("engine",1);
        auto& work=studio.operations();
        QSignalSpy ended(&work,&Work::ready);
        for (const bool duringCheck : {false,true}) {
            QVERIFY(!studio.grabWindow().isNull());
            bool requested=false;
            auto signal=connect(&work,&Work::changed,&studio,[&] {
                if (duringCheck && !requested && work.activity()["stage"].toString().startsWith("Vérification du clip")) {
                    requested=true;
                    work.cancel();
                }
            });
            QVERIFY(press(studio,"compressSelection"));
            QVERIFY(work.running());
            QCOMPARE(work.result(0)["source"].toString(),b);
            if (!duringCheck) QVERIFY(press(studio,"compressionStop"));
            QTRY_VERIFY_WITH_TIMEOUT(!work.running(),16000);
            disconnect(signal);
            QCOMPARE(requested,duringCheck);
            QCOMPARE(ended.count(),1); ended.clear();
            QVERIFY(work.activity()["cancelled"].toBool());
            QCOMPARE(work.activity()["ok"].toInt(),0);
            QVERIFY(!work.activity()["stopping"].toBool());
            auto* title=visual(scene,"compressionSummary"); QVERIFY(title);
            QCOMPARE(title->property("text").toString(),QString("Compression annulée"));
            for (int i=0;i<2;++i) QCOMPARE(work.result(i)["state"].toString(),QString("Annulé"));
            const QDir folder(config.libraryPath);
            QCOMPARE(folder.entryList(QDir::Files|QDir::Hidden,QDir::Name),QStringList({"Premier.mp4","Suivant.mp4"}));
            QTRY_VERIFY_WITH_TIMEOUT(visual(scene,"storage-done"),1500);
            QVERIFY(QMetaObject::invokeMethod(scene,"clear"));
            QVERIFY(press(studio,"compressionStop")); QVERIFY(work.mode().isEmpty());
        }
        healthy(studio);
    }
    void personalThemes() {
        QTemporaryDir directory; QVERIFY(directory.isValid());
        const auto configPath=directory.filePath("config"); ConfigStore store(configPath);
        auto config=AppConfig::defaults(); config.motion=3;
        config.libraryPath=directory.filePath("library"); QString error;
        QVERIFY(QDir().mkpath(config.libraryPath)); QVERIFY(store.save(config,error));
        QVariantMap original;
        {
            Studio studio(configPath,true);
            QVERIFY(studio.initialize());
            studio.show();
            auto* scene=visual(studio.rootObject(),"scene"); QVERIFY(scene);
            scene->setProperty("detail",3); scene->setProperty("page",6);
            auto* themes=studio.preferences();
            QCOMPARE(themes->themes().size(),3);
            QVERIFY(press(studio,"theme2"));
            QTRY_COMPARE_WITH_TIMEOUT(studio.palette()["style"].toInt(),2,700);
            themes->custom("background","#1B1829");
            themes->custom("angle",225);
            themes->custom("accent","#FFE088");
            original=studio.palette();
            QCOMPARE(original["style"].toInt(),2);
            QCOMPARE(original["angle"].toInt(),225);
            themes->keepTheme(0,"Soir");
            themes->preset(1); themes->keepTheme(1,"Lilas");
            themes->preset(0); themes->keepTheme(2,"Lagon");
            QVERIFY(themes->importTheme("CLIPS1-1-101C24-FFD3A4-FFFFFC-FFD581-0B172A"));
            QCOMPARE(studio.palette()["style"].toInt(),1);
            QCOMPARE(studio.palette()["end"].toString(),QString("#0b172a"));
            QCOMPARE(studio.palette()["duo"].toString(),QString("#ffd581"));
            themes->keepTheme(3,"Pêche");
            themes->keepTheme(-1,"Cinquième");
            QCOMPARE(themes->favorites().size(),4);
            themes->removeTheme(1);
            QCOMPARE(themes->favorites().at(2).toMap()["name"].toString(),QString("Lagon"));
            themes->keepTheme(-1,"Éclipse"); themes->renameTheme(1,"Aurore");
            QCOMPARE(themes->favorites().at(1).toMap()["name"].toString(),QString("Aurore"));
            QVERIFY(press(studio,"themeSlot0"));
            QTRY_COMPARE_WITH_TIMEOUT(studio.palette(),original,900);
            QVERIFY(studio.saveConfig(false));
            healthy(studio);
        }
        AppConfig stored; QVERIFY(store.load(stored,error));
        QCOMPARE(stored.savedThemes.size(),4);
        QCOMPARE(stored.theme.base,2);
        Studio studio(configPath,true);
        QVERIFY(studio.initialize()); studio.show();
        auto* themes=studio.preferences();
        QCOMPARE(studio.palette(),original);
        QVERIFY(themes->favorites().at(0).toMap()["selected"].toBool());
        themes->preset(0);
        QVERIFY(themes->importTheme(stored.savedThemes[0].section('|',0,0)));
        QCOMPARE(studio.palette(),original);
        QVERIFY(!themes->importTheme("CLIPS1-2-abc"));
        QCOMPARE(studio.palette(),original);
        // Old native codes have no suffix and infer the backdrop by palette.
        QVERIFY(themes->importTheme("clipsapp-theme-080F1E-81BDFF-EFF6FF-0B172A-83E1F3-135"));
        QCOMPARE(studio.palette()["style"].toInt(),2);
        themes->preset(0);
        studio.revertConfig();
        QCOMPARE(studio.palette(),original);
        healthy(studio);
    }
    void levelPeaksAndCaptureTile() {
#ifdef Q_OS_WIN
        auto tap=WindowsAudio::levels("test-audio");
        tap->sample({.8f,-.5f});
        QCOMPARE(tap->left.load(),0.f);
        tap->watching=true;
        WindowsAudio::levels("test-audio")->sample({-.25f,.125f,.5f,-.75f});
        tap->sample({.25f,.375f});
        QCOMPARE(tap->left.exchange(0),.5f);
        QCOMPARE(tap->right.exchange(0),.75f);
        QCOMPARE(WindowsAudio::levels("other")->left.load(),0.f);
        tap->watching=false;
        if (QGuiApplication::platformName()!="windows") return;
        // Only this test window is a thumbnail source, never the desktop.
        QQuickWindow source,host;
        source.setTitle("Clipsapp QA - Vignette");
        source.setColor(Qt::cyan);
        for (auto* view:{&source,&host}) {
            view->setFlag(Qt::WindowDoesNotAcceptFocus);
            view->setFlag(Qt::Tool);
            view->setGeometry(-29000,-29000,640,360);
            view->show();
        }
        CaptureThumbnail tile(host.contentItem());
        tile.setSize(QSizeF(320,180));
        const auto id="window:"+QCoreApplication::applicationFilePath().toCaseFolded()+"|"+source.title();
        tile.setTarget(id);
        QTRY_VERIFY_WITH_TIMEOUT(tile.ready(),2500);
        source.setTitle("Clipsapp QA - Nouvelle page");
        tile.setVisible(false);
        QVERIFY(!tile.ready());
        tile.setVisible(true);
        QTRY_VERIFY_WITH_TIMEOUT(tile.ready(),2500);
        tile.setTarget({});
        QVERIFY(!tile.ready());
#endif
    }
    void clipControlsAndExport() {
        QTemporaryDir directory; QVERIFY(directory.isValid());
        const auto settings=directory.filePath("session");
        ConfigStore store(settings);
        auto config=AppConfig::defaults(); config.motion=3; config.permanentDelete=true;
        config.libraryPath=directory.filePath("clips");
        QString error; QVERIFY(store.save(config,error));
        QVERIFY(QDir().mkpath(config.libraryPath));
        const auto path=config.libraryPath+"/Partie.mp4";
        QVERIFY(sample(path,true));
        QFile original(path); QVERIFY(original.open(QIODevice::ReadWrite));
        QVERIFY(original.setFileTime(QDateTime::currentDateTime().addDays(-16),QFileDevice::FileModificationTime));
        original.close();
        const auto date=QFileInfo(path).lastModified();
        Studio studio(settings,true); QVERIFY(studio.initialize()); studio.show();
        auto& shelf=studio.clips(); auto& deck=studio.player(); auto& work=studio.operations();
        auto* const scene=visual(studio.rootObject(),"scene"); QVERIFY(scene);
        QTRY_COMPARE_WITH_TIMEOUT(shelf.count(),1,5000);
        shelf.sortBy(2,false); shelf.setQuery("partie"); shelf.setPeriod(1); shelf.setStarsOnly(true);
        shelf.resetFilters();
        QCOMPARE(shelf.count(),1); QCOMPARE(shelf.sortKey(),0);
        QVERIFY(shelf.descending() && shelf.query().isEmpty() && !shelf.property("starsOnly").toBool());
        QVERIFY(!visual(scene,"shortcut-marks") && !visual(scene,"shortcut-yesterday") && !visual(scene,"shortcut-drafts"));
        auto* favorites=visual(scene,"shortcut-favorites"); auto* all=visual(scene,"shortcut-all");
        QVERIFY(favorites && all && favorites->y()>all->y());
        auto from=centre(favorites),to=centre(all);
        QTest::mousePress(&studio,Qt::LeftButton,Qt::NoModifier,from);
        QTest::mouseMove(&studio,to,25);
        QTest::mouseRelease(&studio,Qt::LeftButton,Qt::NoModifier,to);
        QTRY_VERIFY_WITH_TIMEOUT(studio.options()["shortcutOrder"].toStringList().value(0)=="favorites",1200);
        shelf.select(path);
        QTRY_VERIFY_WITH_TIMEOUT(deck.ready(),5000);
        QVERIFY(press(studio,"reviewFavorite"));
        QVERIFY(shelf.single()->favorite);
        QVERIFY(press(studio,"reviewFavorite"));
        QVERIFY(!shelf.single()->favorite);
        const auto duration=deck.duration();
        QVERIFY(QMetaObject::invokeMethod(scene,"share",Q_ARG(QVariant,QVariant(QStringList{path}))));
        QTRY_COMPARE_WITH_TIMEOUT(scene->property("page").toInt(),11,1500);
        deck.shareRange(300,820);
        QCOMPARE(deck.begin(),300); QCOMPARE(deck.end(),820);
        scene->setProperty("page",0);
        QCOMPARE(deck.begin(),0); QCOMPARE(deck.end(),duration);
        QVERIFY(!shelf.single()->draft);
        deck.mark(810,"Action");
        QTRY_VERIFY_WITH_TIMEOUT(visual(scene,"reviewMark-810"),1200);
        studio.grabWindow();
        auto* marker=visual(scene,"reviewMark-810");
        QTest::mouseDClick(&studio,Qt::LeftButton,Qt::NoModifier,centre(marker));
        QTRY_COMPARE_WITH_TIMEOUT(scene->property("page").toInt(),3,1500);
        auto* editor=visual(scene,"editor"); QVERIFY(editor);
        QCOMPARE(editor->property("tab").toInt(),3);
        editor->setProperty("tab",0);
        studio.grabWindow();
        auto* flag=visual(scene,"editorMark-810"); QVERIFY(flag);
        QTest::mouseDClick(&studio,Qt::LeftButton,Qt::NoModifier,centre(flag));
        QCOMPARE(editor->property("tab").toInt(),3);
        QVERIFY(!scene->property("modal").toBool()); QCOMPARE(deck.marks().size(),1);
        deck.range(200,1500);
        QVERIFY(work.exportFile(config.libraryPath,"Extrait",0,0,0,true));
        QVERIFY(visual(scene,"nav-0")->property("progress").toBool());
        QVERIFY(!visual(scene,"nav-2")->property("progress").toBool());
        // Background export must reopen the successful result automatically, over another page.
        scene->setProperty("page",6);
        QVERIFY(QMetaObject::invokeMethod(scene,"openSheet",Q_ARG(QVariant,QVariant("UpdatePanel")),Q_ARG(QVariant,QVariant(QVariantMap{}))));
        QVERIFY(scene->property("modal").toBool());
        QTRY_VERIFY_WITH_TIMEOUT(!work.running(),30000);
        QVERIFY2(work.result(0)["ok"].toBool(),qPrintable(work.result(0)["detail"].toString()));
        const auto target=work.result(0)["target"].toString();
        QCOMPARE(QFileInfo(target).lastModified(),date);
        QTRY_VERIFY_WITH_TIMEOUT(shelf.item(target),4000);
        QCOMPARE(shelf.item(target)->file.modified,date);
        QTRY_VERIFY_WITH_TIMEOUT(visual(scene,"removeOriginal"),2000);
        auto* result=visual(scene,"result-dialog"); QVERIFY(result);
        QCOMPARE(scene->property("page").toInt(),6);
        QVERIFY(!result->property("remove").toBool());
        QVERIFY(press(studio,"removeOriginal"));
        QVERIFY(result->property("remove").toBool());
        QVERIFY(press(studio,"finishExport"));
        QVERIFY(scene->property("modal").toBool()); // previously open sheet restored
        QVERIFY(QMetaObject::invokeMethod(scene,"clear"));
        QCOMPARE(studio.pendingTrash(),1);
        studio.undoTrash();
        QVERIFY(QFileInfo::exists(path) && QFileInfo::exists(target));
        AppConfig saved; QVERIFY(store.load(saved,error));
        QVERIFY(saved.removeAfterExport); QCOMPARE(saved.shortcutOrder.value(0),QString("favorites"));
        scene->setProperty("page",0);
        shelf.selectAll();
        QTRY_VERIFY_WITH_TIMEOUT(visual(scene,"batchFavorite"),1000);
        QVERIFY(press(studio,"batchFavorite"));
        QCOMPARE(shelf.selectedInfo()["stars"].toInt(),2);
        QVERIFY(press(studio,"batchFavorite"));
        QCOMPARE(shelf.selectedInfo()["stars"].toInt(),0);
        healthy(studio);
    }
    void stationaryDialogs() {
        QTemporaryDir directory; QVERIFY(directory.isValid());
        const auto session=directory.filePath("session");
        auto config=AppConfig::defaults(); config.motion=1;
        config.libraryPath=directory.filePath("clips");
        QVERIFY(QDir().mkpath(config.libraryPath));
        QString error; QVERIFY(ConfigStore(session).save(config,error));
        Studio studio(session,true); QVERIFY(studio.initialize()); studio.show();
        auto* const scene=visual(studio.rootObject(),"scene"); QVERIFY(scene);
        scene->setProperty("page",6);
        auto* const workspace=visual(scene,"workspaceScene"); QVERIFY(workspace);
        QSignalSpy scale(workspace,&QQuickItem::scaleChanged);
        QSignalSpy opacity(workspace,&QQuickItem::opacityChanged);
        QTest::qWait(320);
        QVERIFY(press(studio,"chooseCapture"));
        auto* picker=visual(scene,"capturePicker"); QVERIFY(picker);
        picker->setProperty("sourceTab",1);
        auto* grid=visual(scene,"captureGrid"); QVERIFY(grid);
        QTRY_VERIFY_WITH_TIMEOUT(!studio.preferences()->discovering(),5000);
        QVariantList windows;
        for (int i=0;i<16;++i)
            windows.append(QVariantMap{{"id",QString("window:%1").arg(i)},{"text",QString("Application %1").arg(i)}});
        QVERIFY(grid->setProperty("model",windows));
        QTRY_COMPARE_WITH_TIMEOUT(grid->property("count").toInt(),16,1200);
        QTest::qWait(250);
        const auto step=grid->property("cellHeight").toReal();
        const auto first=grid->property("originY").toReal();
        for (int i=0;i<10;++i) {
            QTest::wheelEvent(&studio,centre(grid),QPoint(0,i%2?120:-120));
            QCoreApplication::processEvents();
            QCOMPARE(grid->property("contentY").toReal(),first+(i%2?0:step));
            QVERIFY(!grid->property("flicking").toBool());
        }
        QTest::qWait(80);
        QCOMPARE(grid->property("contentY").toReal(),first);
        QVERIFY(QMetaObject::invokeMethod(picker,"dismiss"));
        QTest::qWait(250);
        scene->setProperty("detail",1);
        QTest::qWait(400);
        QVERIFY(press(studio,"addAudioSource"));
        auto* drawer=visual(scene,"sourcePanel"); QVERIFY(drawer);
        QTest::qWait(260);
        QCOMPARE(drawer->property("slide").toReal(),0.);
        QVERIFY(QMetaObject::invokeMethod(drawer,"dismiss"));
        QVERIFY(drawer->property("closing").toBool());
        QTRY_VERIFY_WITH_TIMEOUT(!scene->property("modal").toBool(),800);
        QCOMPARE(scale.count(),0); QCOMPARE(opacity.count(),0);
        QCOMPARE(workspace->mapToScene(QPointF()),scene->mapToScene(QPointF()));
        healthy(studio);
    }
    void sourceRouting() {
        QTemporaryDir directory; QVERIFY(directory.isValid());
        const auto path=directory.filePath("configuration");
        ConfigStore store(path);
        auto config=AppConfig::defaults(); config.motion=3;
        config.libraryPath=directory.filePath("media"); QString error;
        QVERIFY(QDir().mkpath(config.libraryPath)); QVERIFY(store.save(config,error));
        Studio studio(path,true);
        QVERIFY(studio.initialize()); studio.show();
        auto* scene=visual(studio.rootObject(),"scene"); QVERIFY(scene);
        scene->setProperty("page",6);
        QTest::qWait(100); studio.grabWindow();
        QVERIFY(press(studio,"chooseCapture"));
        auto* picker=visual(scene,"capturePicker"); QVERIFY(picker);
        QCOMPARE(picker->property("sourceTab").toInt(),0);
        auto* tabs=visual(scene,"captureTabs"); QVERIFY(tabs);
        QVERIFY(QMetaObject::invokeMethod(tabs,"picked",Q_ARG(int,1)));
        QCOMPARE(picker->property("sourceTab").toInt(),1);
        studio.grabWindow();
        QVERIFY(QMetaObject::invokeMethod(picker,"dismiss"));
        scene->setProperty("detail",1);
        QTest::qWait(100); studio.grabWindow();
        QVERIFY(press(studio,"addAudioSource"));
        QTest::qWait(100); studio.grabWindow();
        auto* source=visual(scene,"sourcePanel"); QVERIFY(source);
        QVERIFY(source->property("compact").toBool());
        auto* apply=visual(source,"sourceApply"); QVERIFY(apply);
        QVERIFY(!apply->property("available").toBool());
        QVERIFY(press(studio,"sourceTarget"));
        QTRY_VERIFY_WITH_TIMEOUT(visual(scene,"processSearch"),1000);
        auto* search=visual(scene,"processSearch");
        search->setProperty("text","NoClipsappProcessWithThisName.exe");
        studio.grabWindow();
        QVERIFY(!visual(scene,"option0"));
        search->setProperty("text",".exe");
        QTRY_VERIFY_WITH_TIMEOUT((studio.grabWindow(),visual(scene,"option0")),3500);
        QVERIFY(press(studio,"option0"));
        QVERIFY(!source->property("target").toString().isEmpty());
        source->setProperty("target","C:/Fixtures/Chat.exe");
        source->setProperty("targetName","Chat.exe");
        QVERIFY(press(studio,"sourceLane"));
        QTRY_VERIFY_WITH_TIMEOUT(scene->property("menuOpen").toBool(),400);
        studio.grabWindow();
        QTRY_VERIFY_WITH_TIMEOUT(visual(scene,"option2"),800);
        QVERIFY(press(studio,"option2"));
        QVERIFY(press(studio,"sourceLevels"));
        QTRY_VERIFY_WITH_TIMEOUT(scene->property("menuOpen").toBool(),400);
        studio.grabWindow();
        QTRY_VERIFY_WITH_TIMEOUT(visual(scene,"option3"),800);
        QVERIFY(press(studio,"option3"));
        QCOMPARE(source->property("gain").toInt(),75);
        auto* input=visual(source,"sourceLevel"); QVERIFY(input);
        QTest::mouseClick(&studio, Qt::LeftButton, Qt::NoModifier, centre(input));
        QTest::keyClick(&studio,Qt::Key_A,Qt::ControlModifier);
        QTest::keyClick(&studio,Qt::Key_7); QTest::keyClick(&studio,Qt::Key_2);
        QCOMPARE(input->property("text").toString(),QString("72"));
        QCOMPARE(source->property("gain").toInt(),72);
        QCOMPARE(source->property("mixPolicy").toInt(),-1);
        QVERIFY(source->property("excluded").toBool());
        QVERIFY(press(studio,"sourceExclusion"));
        QTRY_VERIFY_WITH_TIMEOUT(scene->property("menuOpen").toBool(),400);
        studio.grabWindow();
        QTRY_VERIFY_WITH_TIMEOUT(visual(scene,"option1"),800);
        QVERIFY(press(studio,"option1"));
        QVERIFY(!source->property("excluded").toBool());
        QVERIFY(press(studio,"sourceApply"));
        QVERIFY(!studio.operations().running());
        QVERIFY(!scene->property("modal").toBool());
        QCOMPARE(studio.profileData()["sources"].toList().size(),4);
        QCOMPARE(studio.preferences()->captureInfo()["volume"].toList().at(2).toInt(),72);
        QVERIFY(studio.saveConfig(false));
        AppConfig saved; QVERIFY(store.load(saved,error));
        const auto* p=saved.activeProfile();
        QCOMPARE(p->sources[3].trackId,p->tracks[2].id);
        QCOMPARE(p->sources[3].name,QString("Chat"));
        QVERIFY(p->sources[3].excludeFromMix.has_value() && !*p->sources[3].excludeFromMix);
        QVERIFY(!applicationExclusions(p->sources[1],*p).contains("c:/fixtures/chat.exe"));
        QVERIFY(QMetaObject::invokeMethod(scene,"openSheet",Q_ARG(QVariant,QVariant("SourcePanel")),Q_ARG(QVariant,QVariant(QVariantMap{{"row",3}}))));
        source=visual(scene,"sourcePanel"); QVERIFY(source && !source->property("compact").toBool());
        QVERIFY(press(studio,"sourceExclusion")); QTRY_VERIFY_WITH_TIMEOUT(scene->property("menuOpen").toBool(),400);
        studio.grabWindow();
        QTRY_VERIFY_WITH_TIMEOUT(visual(scene,"option0"),800);
        QVERIFY(press(studio,"option0")); QCOMPARE(source->property("mixPolicy").toInt(),-1);
        QVERIFY(press(studio,"sourceApply"));
        QVERIFY(studio.saveConfig(false)); QVERIFY(store.load(saved,error));
        p=saved.activeProfile(); QVERIFY(!p->sources[3].excludeFromMix.has_value());
        QVERIFY(applicationExclusions(p->sources[1],*p).contains("c:/fixtures/chat.exe"));
        healthy(studio);
    }
    void settingsFlow() {
        QTemporaryDir directory; QVERIFY(directory.isValid());
        const auto configPath=directory.filePath("config"); ConfigStore store(configPath);
        auto config=AppConfig::defaults(); config.motion=1;
        config.libraryPath=directory.filePath("library"); QString error;
        QVERIFY(QDir().mkpath(config.libraryPath)); QVERIFY(store.save(config,error));
        Studio studio(configPath,true);
        QVERIFY(studio.initialize());
        studio.show(); QTest::qWait(550);
        auto* scene=visual(studio.rootObject(),"scene"); QVERIFY(scene);
        auto* save=visual(scene,"save-clip"); QVERIFY(save);
        QVERIFY(!save->property("keyboard").toBool());
        QTest::mouseMove(&studio,centre(save));
        QTRY_VERIFY_WITH_TIMEOUT(visual(scene,"hint"),1600);
        auto* hint=visual(scene,"hint"); QVERIFY(hint);
        hint->setProperty("spec",QVariantMap{{"title",QString(126,'x')}});
        QTRY_VERIFY_WITH_TIMEOUT(hint->height()>74 && hint->width()<=460,500);
        auto capture=studio.capture();
        capture["active"]=true; capture["canSave"]=true; capture["recording"]=true; capture["elapsed"]="00:35";
        capture["capacity"]="01:00"; capture["recordClock"]="00:24";
        auto* replay=visual(scene,"replay"); auto* record=visual(scene,"record");
        QVERIFY(replay && record);
        replay->setProperty("stateData",capture); record->setProperty("stateData",capture);
        QVERIFY(save->property("keyboard").toBool());
        QVERIFY(record->property("running").toBool());
        QTRY_COMPARE_WITH_TIMEOUT(hint->property("spec").toMap()["title"].toString(),QString("Sauvegarder le clip"),700);
        QVERIFY(hint->property("spec").toMap()["key"].toString().contains(" + "));
        QTest::mouseMove(&studio,QPoint(40,40)); emit studio.replaySaved();
        QTRY_VERIFY_WITH_TIMEOUT(replay->property("saved").toBool(),300);
        auto* check=visual(scene,"savedCheck"); QVERIFY(check);
        QVERIFY(check->property("progress").toDouble()<1);
        QTRY_COMPARE_WITH_TIMEOUT(check->property("progress").toDouble(),1.,750);
        const auto output=QDir(QCoreApplication::applicationDirPath()).filePath("ui-previews");
        QDir().mkpath(output);
        QVERIFY(studio.grabWindow().copy(912,0,532,72).save(output+"/qml-capture-active.png"));
        replay->setProperty("stateData",studio.capture()); record->setProperty("stateData",studio.capture());
        QVERIFY(!visual(scene,"savedCheck"));
        scene->setProperty("detail",1);
        scene->setProperty("page",6);
        auto* wave=visual(scene,"route1"); QVERIFY(wave);
        const auto start=centre(wave);
        QVERIFY(press(studio,"route1")); QTest::qWait(210);
        QVERIFY(scene->property("menuOpen").toBool());
        studio.grabWindow();
        QVERIFY(press(studio,"option0")); QTest::qWait(280);
        const auto route=[&](int source) {return studio.profileData()["sources"].toList().at(source).toMap()["trackId"].toString();};
        const auto track=[&](int lane) {return studio.profileData()["tracks"].toList().at(lane).toMap()["id"].toString();};
        QCOMPARE(route(1),track(0));
        QVERIFY(visual(scene,"route1"));
        QCOMPARE(centre(visual(scene,"route1")),start);
        QVERIFY(press(studio,"route1")); QTest::qWait(210);
        QVERIFY(studio.grabWindow().save(output+"/qml-change-destination.png"));
        QVERIFY(scene->property("menuOpen").toBool());
        QVERIFY(press(studio,"option1")); QTest::qWait(275);
        QCOMPARE(route(1),track(1));
        auto* output0=visual(scene,"destination0"); auto* output1=visual(scene,"destination1");
        QVERIFY(output0 && output1);
        const auto startPoint=centre(output1),target=centre(output0)+QPoint(28,0);
        QTest::mousePress(&studio,Qt::LeftButton,Qt::NoModifier,startPoint);
        QTest::mouseMove(&studio,(startPoint+target)/2,25);
        QTest::mouseMove(&studio,target,25);
        QTest::mouseRelease(&studio,Qt::LeftButton,Qt::NoModifier,target,25);
        QTRY_COMPARE_WITH_TIMEOUT(route(1),track(0),1000);
        QVERIFY(!scene->property("menuOpen").toBool());
        QCOMPARE(centre(visual(scene,"route1")),start);
        QVERIFY(studio.dirty()); studio.revertConfig(); QCOMPARE(route(1),track(1));
        QTest::qWait(280);
        QTest::mousePress(&studio,Qt::LeftButton,Qt::NoModifier,startPoint);
        QTest::mouseMove(&studio,(startPoint+target)/2,25);
        QTest::mouseMove(&studio,target,25);
        QTest::keyClick(&studio,Qt::Key_Escape);
        QTest::mouseMove(&studio,target+QPoint(1,1),20);
        QTest::mouseRelease(&studio,Qt::LeftButton,Qt::NoModifier,target,25);
        QCOMPARE(scene->property("page").toInt(),6);
        QCOMPARE(route(1),track(1));
        QVERIFY(!studio.dirty());
        scene->setProperty("detail",2); QTest::qWait(410);
        // Model another edition holding three keys without registering any
        // shortcut on the test desktop. Only the exact saved keys should warn.
        {
            auto* prefs=studio.preferences();
            auto* status=visual(scene,"key-status"); QVERIFY(status);
            auto* shot=visual(scene,"shortcut-3"); QVERIFY(shot);
            auto* zone=visual(scene,"shortcut-4"); QVERIFY(zone);
            QVERIFY(!config.screenshotHotkey.isEmpty());
            prefs->setKeyConflict(Preferences::RecordKey,config.recordHotkey);
            prefs->setKeyConflict(Preferences::MarkKey,config.bookmarkHotkey);
            prefs->setKeyConflict(Preferences::ShotKey,config.screenshotHotkey);
            QCOMPARE(status->property("text").toString(),QString("3 raccourcis indisponibles"));
            QCOMPARE(shot->property("icon").toString(),QString("warn"));
            QVERIFY(zone->property("icon").toString().isEmpty());
            QTest::qWait(110);
            QVERIFY(studio.grabWindow().save(output+"/qml-hotkey-conflicts.png"));
            QSignalSpy retry(prefs,&Preferences::retryRequested);
            QVERIFY(press(studio,"key-retry"));
            QCOMPARE(retry.count(),1);
            QVERIFY(prefs->bind(3,"Ctrl+Shift+F6"));
            QCOMPARE(status->property("text").toString(),QString("2 raccourcis indisponibles"));
            QVERIFY(!visual(scene,"key-retry")->property("available").toBool());
            studio.revertConfig();
            QVERIFY(visual(scene,"key-retry")->property("available").toBool());
            prefs->setKeyConflict(Preferences::RecordKey,{});
            prefs->setKeyConflict(Preferences::MarkKey,{});
            QCOMPARE(status->property("text").toString(),QString("Un raccourci indisponible"));
            QVERIFY(prefs->bind(3,"Ctrl+Shift+F6"));
            QVERIFY(shot->property("icon").toString().isEmpty());
            QCOMPARE(status->property("text").toString(),QString("Raccourci à vérifier"));
            studio.revertConfig();
            QCOMPARE(shot->property("icon").toString(),QString("warn"));
            prefs->setKeyConflict(Preferences::ShotKey,{});
            QVERIFY(shot->property("icon").toString().isEmpty());
            QVERIFY(!studio.dirty());
        }
        auto open=[&](const QString& name,const QVariantMap& args){
            const auto ok=QMetaObject::invokeMethod(scene,"openSheet",Q_ARG(QVariant,QVariant(name)),Q_ARG(QVariant,QVariant(args)));
            QTest::qWait(366);
            studio.grabWindow();
            return ok && scene->property("modal").toBool();
        };
        QVERIFY(press(studio,"padChange-0")); QTest::qWait(366);
        auto* pad=visual(scene,"padPanel"); QVERIFY(pad);
        QVERIFY(!pad->property("shot").toBool());
        QTest::keyClick(&studio,Qt::Key_Tab);
        if (studio.activeFocusItem()) {
            auto* active=studio.activeFocusItem();
            while (active && active!=pad) active=active->parentItem();
            QVERIFY2(active,"The shortcut dialog leaked keyboard focus to the settings page.");
        }
        QVERIFY(press(studio,"padButton0"));
        QCOMPARE(pad->property("buttons").toInt(),0x100);
        QVERIFY(press(studio,"padButton1"));
        QCOMPARE(pad->property("buttons").toInt(),0x300);
        QVERIFY(press(studio,"padAction-1"));
        QVERIFY(pad->property("shot").toBool());
        QCOMPARE(pad->property("buttons").toInt(),0);
        QVERIFY(press(studio,"padButton0"));
        QVERIFY(pad->property("conflict").toBool()); QVERIFY(!pad->property("valid").toBool());
        QVERIFY(press(studio,"padButton0")); QVERIFY(press(studio,"padButton14"));
        QCOMPARE(pad->property("buttons").toInt(),0x1000);
        QVERIFY(press(studio,"padAction-0"));
        QCOMPARE(pad->property("buttons").toInt(),0x300);
        QVERIFY(press(studio,"padApply")); QVERIFY(!scene->property("modal").toBool());
        QCOMPARE(studio.preferences()->pad()["replay"].toInt(),0x300);
        QCOMPARE(studio.preferences()->pad()["screenshot"].toInt(),0x1000);
        QVERIFY(press(studio,"padChange-1")); QTest::qWait(366);
        pad=visual(scene,"padPanel"); QVERIFY(pad);
        QVERIFY(pad->property("shot").toBool());
        QCOMPARE(pad->property("buttons").toInt(),0x1000);
        QVERIFY(press(studio,"padDevice"));
        QTRY_VERIFY_WITH_TIMEOUT(scene->property("menuOpen").toBool(),400);
        studio.grabWindow(); // create the menu delegates even on the offscreen backend
        QTRY_VERIFY_WITH_TIMEOUT(visual(scene,"option3"),800);
        // QuickMenu lives above the dialog, outside press()'s pad-only scope.
        QTest::mouseClick(&studio,Qt::LeftButton,Qt::NoModifier,centre(visual(scene,"option3")));
        QTest::qWait(355);
        QCOMPARE(pad->property("chosen").toString(),QString("steam"));
        QCOMPARE(pad->property("buttons").toInt(),0);
        QCOMPARE(pad->property("other").toInt(),0);
        QVERIFY(press(studio,"padButton0"));
        QVERIFY(!pad->property("conflict").toBool()); // PS replay does not block Steam
        QVERIFY(press(studio,"padClear")); QVERIFY(press(studio,"padButton14"));
        QVERIFY(press(studio,"padApply")); QVERIFY(!scene->property("modal").toBool());
        QCOMPARE(studio.preferences()->pad()["screenshot"].toInt(),0x1000);
        QVERIFY(open("PadPanel",{{"chosen","xbox"},{"shot",true}}));
        pad=visual(scene,"padPanel"); QVERIFY(pad);
        auto& controller=studio.preferences()->controller();
        const auto feed=[&](int index,int mask) {
            return QMetaObject::invokeMethod(&controller,"receive",Qt::DirectConnection,Q_ARG(int,index),Q_ARG(int,mask),Q_ARG(unsigned,0u));
        };
        QVERIFY(controller.learning());
        studio.hide();
        QTRY_VERIFY_WITH_TIMEOUT(!controller.learning(),400);
        const auto initialMask=pad->property("buttons").toInt();
        QVERIFY(feed(0,0)); QVERIFY(feed(0,0x2000)); QVERIFY(feed(0,0));
        QCOMPARE(pad->property("buttons").toInt(),initialMask);
        studio.show();
        QTRY_VERIFY_WITH_TIMEOUT(controller.learning(),500);
        QVERIFY(feed(0,0)); QVERIFY(feed(4,0));
        QVERIFY(feed(4,Gamepad::sonyMask(0x20,0xffff))); QVERIFY(feed(4,Gamepad::sonyMask(0x60,0xffff))); QVERIFY(feed(4,0));
        QCOMPARE(pad->property("chosen").toString(),QString("ps"));
        QCOMPARE(pad->property("buttons").toInt(),0x10200);
        QVERIFY(feed(0,0x1000)); QVERIFY(feed(0,0));
        QCOMPARE(pad->property("chosen").toString(),QString("xbox"));
        QCOMPARE(pad->property("buttons").toInt(),0x1000);
        QVERIFY(press(studio,"padApply"));
        QVERIFY(!controller.learning());
        QVERIFY(open("PadPanel",{{"chosen","ps"}}));
        pad=visual(scene,"padPanel"); QVERIFY(pad);
        QVERIFY(feed(8,0)); QVERIFY(feed(8,1<<25)); QVERIFY(feed(8,(1<<25)|(1<<28))); QVERIFY(feed(8,0));
        QCOMPARE(pad->property("chosen").toString(),QString("steam"));
        QCOMPARE(pad->property("buttons").toInt(),(1<<25)|(1<<28));
        QTest::qWait(335);
        QVERIFY(studio.grabWindow().save(output+"/qml-pad-rear.png"));
        QVERIFY(press(studio,"padApply"));
        QCOMPARE(studio.preferences()->pad()["replay"].toInt(),(1<<25)|(1<<28));
        QVERIFY(studio.saveConfig(false));
        AppConfig configured; QVERIFY(store.load(configured,error));
        QCOMPARE(configured.padButtons("steam:1").replay,(1<<25)|(1<<28));
        QCOMPARE(configured.padButtons("ps:1").screenshot,0x10200);
        QCOMPARE(configured.padButtons("ps:1").replay,0x300);
        QCOMPARE(configured.padButtons("ps:2").replay,0);
        QCOMPARE(configured.padButtons("steam:2").screenshot,0);
        QCOMPARE(configured.padButtons("xbox:1").screenshot,0x1000);
        QCOMPARE(configured.padButtons("ds4").replay,0);
        QVERIFY(controller.showingSteam() && controller.steamConnected() && !controller.showingSony());
        QVERIFY(feed(4,0x4000)); QCOMPARE(studio.preferences()->pad()["replay"].toInt(),0x300);
        QVERIFY(feed(8,0x20)); QVERIFY(feed(4,0)); QVERIFY(feed(8,0));
        QCOMPARE(studio.preferences()->pad()["replay"].toInt(),(1<<25)|(1<<28));
        QVERIFY(feed(8,-1)); QVERIFY(!controller.steamConnected());
        QVERIFY(feed(0,0x1000)); QVERIFY(feed(0,0));
        QVERIFY(studio.preferences()->bindPad(false,0x300));
        // Test actual button geometry for all four controllers. The legacy
        // small diagram behind the dialog must never receive the pointer.
        for (const auto& model:QStringList{"ps","ds4","xbox","steam"}) {
            QVERIFY(open("PadPanel",{{"chosen",model},{"buttons",0}}));
            auto* panel=visual(scene,"padPanel"); QVERIFY(panel);
            const int bits[]={8,9,16,17,0,3,1,2,5,4,6,7,15,13,12,14,18,19};
            const bool sony=model=="ps" || model=="ds4";
            const int count=model=="steam"?24:model=="xbox"?17:18;
            for (int n=0;n<count;++n) {
                const auto button="padButton"+QString::number(n);
                QVERIFY2(press(studio,button),qPrintable(model+" "+button));
                const int expected=(n<16 || (sony && n<18))?1<<bits[n]:model=="steam"?1<<(n+5):0;
                QVERIFY2(panel->property("buttons").toInt()==expected,qPrintable(model+" "+button));
                if (expected) { QVERIFY(press(studio,button)); QCOMPARE(panel->property("buttons").toInt(),0); }
            }
            QVERIFY(QMetaObject::invokeMethod(scene,"closeSheet"));
        }
        QVERIFY(open("KeyPanel",{{"label","Capturer une zone"},{"action",4}}));
        auto* keyboard=visual(scene,"keyPanel"); QVERIFY(keyboard);
        QTest::keyClick(&studio,Qt::Key_F7,Qt::ControlModifier|Qt::ShiftModifier);
        QCOMPARE(keyboard->property("input").toString(),QString("Ctrl+Shift+F7"));
        QVERIFY(press(studio,"keyApply")); QVERIFY(!scene->property("modal").toBool());
        scene->setProperty("detail",3); QTest::qWait(385);
        const auto cues=studio.preferences()->soundBank(false);
        QCOMPARE(cues.size(),8); QCOMPARE(studio.preferences()->soundBank(true).size(),7);
        QCOMPARE(cues.at(2).toMap()["duration"].toInt(),660);
        QCOMPARE(cues.at(6).toMap()["peaks"].toList().size(),73);
        QVERIFY(press(studio,"sound-2")); QTest::qWait(365);
        studio.grabWindow();
        QVERIFY(visual(scene,"sounds"));
        QVERIFY(press(studio,"soundRow-6")); QTest::qWait(230);
        QVERIFY(studio.grabWindow().save(output+"/qml-catalogue.png"));
        QVERIFY(press(studio,"soundApply"));
        QTRY_VERIFY_WITH_TIMEOUT(!scene->property("modal").toBool(),800);
        QCOMPARE(studio.options()["recording"].toMap()["soundId"].toString(),QString("Lueur"));
        studio.preferences()->set("cursor",true);
        QVERIFY(studio.dirty());
        QVERIFY(studio.saveConfig(false)); QVERIFY(!studio.dirty());
        AppConfig saved; QVERIFY(store.load(saved,error));
        QCOMPARE(saved.padButtons("xbox:1").screenshot,0x1000);
        QCOMPARE(saved.padButtons("xbox:1").replay,0x300);
        QCOMPARE(saved.padButtons("steam:1").replay,(1<<25)|(1<<28));
        QCOMPARE(saved.regionHotkey,QString("Ctrl+Shift+F7"));
        QVERIFY(saved.activeProfile()->video.captureCursor);
        scene->setProperty("detail",4); QTest::qWait(530);
        QVERIFY(visual(scene,"copy-screenshots"));
        QVERIFY(visual(scene,"deletion-mode"));
        QTest::keyClick(&studio,Qt::Key_F1);
        QCOMPARE(scene->property("page").toInt(),6);
        QVERIFY(studio.grabWindow().save(output+"/qml-v1-system.png"));
        healthy(studio);
    }
    // Opt-in fine-grained measurement. Do not mix pass/fail criteria with the
    // display refresh rate or disk throughput of a particular machine.
    void playbackMetrics() {
        if (!qEnvironmentVariableIsSet("CLIPSAPP_QUICK_METRICS")) return;
        QTemporaryDir directory; QVERIFY(directory.isValid());
        const auto configPath=directory.filePath("config"); ConfigStore store(configPath);
        auto config=AppConfig::defaults(); config.clipsView="grid"; config.libraryPath=directory.filePath("library"); config.motion=1;
        QString error; QVERIFY(QDir().mkpath(config.libraryPath)); QVERIFY(store.save(config,error));
        const auto large=qEnvironmentVariableIsSet("CLIPSAPP_QUICK_UHD");
        const auto file=config.libraryPath+"/Lecture.mp4";
        const auto qhd=qEnvironmentVariableIsSet("CLIPSAPP_QUICK_QHD");
        const auto size=large?QSize(3840,2160):qhd?QSize(2560,1440):QSize(1920,1080);
        const auto input=QString("testsrc2=s=%1x%2:r=60:d=6").arg(size.width()).arg(size.height());
        QProcess generator;
        generator.start(QCoreApplication::applicationDirPath()+"/ffmpeg.exe",
            {"-nostdin","-loglevel","error","-f","lavfi","-i",input,
             "-f","lavfi","-i","sine=frequency=250:d=6:sample_rate=48000",
             "-map","0:v","-map","1:a","-map","1:a","-map","1:a","-c:v","libopenh264","-b:v",large?"40M":"15M","-g","60","-threads","4",
             "-c:a","aac","-b:a","96k",file});
        QVERIFY2(generator.waitForFinished(115000) && generator.exitCode()==0,qPrintable(QString::fromUtf8(generator.readAllStandardError())));
        QuickMetrics trace;
        if (qEnvironmentVariableIsSet("CLIPSAPP_QA_READERS")) {
            trace.memory("no-video");
            std::atomic_bool stop{false};
            {
                const auto strip=analyzeClip(file,stop,std::nullopt,[](const ClipAnalysis&){});
                QVERIFY(strip.error.isEmpty());
                trace.memory("analysis");
            }
            trace.memory("no-analysis");
            for (const int mode:{0,1,2}) {
                {
                    ClipReader reader(file,mode!=0);
                    FrameOutput output{{1600,900},{},true};
                    output.scaleOnDevice=mode==2;
                    reader.setFrameOutput(output);
                    reader.seek(0);
                    for (int f=0;f<120;++f) {
                        const int at=f*1000/60;
                        reader.readUntil(at+1,stop,true,-1,at);
                        QVERIFY(!reader.frameAt(at).isNull());
                    }
                    trace.memory("reader-"+QString::number(mode));
                }
                trace.settle(200);
                trace.memory("free-"+QString::number(mode));
            }
            trace.settle(2500); trace.memory("retired");
            return;
        }
        Studio studio(configPath,true);
        const auto room=studio.screen()->availableGeometry();
        studio.setFlag(Qt::WindowTransparentForInput);
        studio.setPosition(room.topLeft()-QPoint(studio.width()-2,studio.height()-2));
        trace.attach(studio); QVERIFY(studio.initialize()); memoryReference(studio); studio.show();
        if (qEnvironmentVariableIsSet("CLIPSAPP_QA_MEMORY"))
            connect(&studio,&Studio::memoryReclaimed,&studio,[](bool ok){qInfo()<<"BACKGROUND RELEASE"<<ok;});
        auto& shelf=studio.clips(); auto& deck=studio.player();
        QTRY_COMPARE_WITH_TIMEOUT(shelf.count(),1,5000);
        auto* const scene=visual(studio.rootObject(),"scene"); QVERIFY(scene);
        QTRY_VERIFY_WITH_TIMEOUT(studio.isExposed(),2000);
        QTRY_VERIFY_WITH_TIMEOUT(shelf.at(0)->duration()>0,5000);
        trace.settle(850);
        trace.memory("ready");
        QElapsedTimer clock;
        qint64 first=-1;
        std::vector<qint64> ticks;
        const auto measured=connect(&deck,&Playback::frameChanged,&studio,[&]{
            if (!deck.hasFrame()) return;
            if (first<0) first=clock.nsecsElapsed();
            ticks.push_back(clock.nsecsElapsed());
        });
        clock.start();
        trace.measure("load-h264",[&]{shelf.select(file);},518);
        QTRY_VERIFY_WITH_TIMEOUT(deck.ready(),6000);
        QCOMPARE(deck.source().size,size);
        QCOMPARE(deck.source().audio.size(),3);
        qInfo().noquote()<<"OPEN"<<size<<"60 fps"<<deck.source().decoder<<"first image in ms"<<first/1.e6;
        auto play=[&](QString tag){
            const auto time=deck.position();
            ticks.clear(); clock.restart();
            trace.measure(tag,[&]{deck.toggle();},3220);
            QVERIFY(deck.playing()); QVERIFY(deck.position()>time+1500);
            const auto elapsed=deck.position()-time;
            deck.pause();
            const auto end=clock.nsecsElapsed();
            std::vector<double> intervals;
            for (size_t i=1;i<ticks.size();++i) intervals.push_back((ticks[i]-ticks[i-1])/1.e6);
            QVERIFY(!intervals.empty());
            std::sort(intervals.begin(),intervals.end());
            auto sample=[&](double q){return qRound(intervals[size_t(q*(intervals.size()-1))]*100)/100.;};
            qInfo().noquote()<<"IMAGES"<<tag<<deck.frame().size()<<ticks.size()<<"new pictures over"<<elapsed<<"ms of video"
                <<"wall-ms"<<end/1.e6<<"p50"<<sample(.5)<<"p95"<<sample(.95)<<"max"<<sample(1)
                <<"over 29ms"<<std::count_if(intervals.begin(),intervals.end(),[](double ms){return ms>29;});
            trace.memory(tag); trace.settle(250);
            deck.seek(250); trace.settle(320);
        };
        play("library");
        if (qEnvironmentVariableIsSet("CLIPSAPP_QA_PAUSE")) {
            // Keep the clip selected throughout. This exercises the case
            // that deselection and hidden-window measurements cannot catch.
            const auto still=[&](int at,const QString& tag) {
                deck.seek(at); deck.finishSeek();
                QTRY_VERIFY_WITH_TIMEOUT(!deck.seeking() && !deck.showingSample(),3000);
                QCOMPARE(deck.position(),at);
                auto* player=deck.findChild<ClipPlayer*>(); QVERIFY(player);
                // The worker can complete a seek just before its queued
                // frameChanged reaches the GUI. Compare settled pixels only.
                QTRY_VERIFY_WITH_TIMEOUT(!player->snapshot().loading &&
                    deck.frame().cacheKey()==player->snapshot().image.cacheKey(),3000);
                const auto image=deck.frame();
                const auto from=deck.begin(),to=deck.end();
                QVERIFY(!image.isNull());
                trace.memory("warm-"+tag);
                trace.settle(1100); trace.memory("early-"+tag);
                trace.settle(2950); trace.memory("light-"+tag);
                if (tag!="short") trace.settle(7550);
                trace.memory("paused-"+tag);
                QCOMPARE(player->snapshot().parked,tag!="short");
                if (tag=="pointer") {
                    auto* review=scene->findChild<QQuickItem*>("preview"); QVERIFY(review);
                    QTest::mouseMove(&studio,centre(review));
                    trace.settle(235);
                    QVERIFY(!player->snapshot().parked);
                    QVERIFY(!deck.prepareResume());
                    QCOMPARE(player->snapshot().image.cacheKey(),image.cacheKey());
                }
                QCOMPARE(deck.position(),at); QCOMPARE(deck.begin(),from); QCOMPARE(deck.end(),to);
                QVERIFY(deck.ready()); QVERIFY(!deck.playing()); QVERIFY(!deck.seeking());
                QCOMPARE(deck.frame().cacheKey(),image.cacheKey());
                QElapsedTimer timer;
                qint64 advanced=-1;
                const auto change=connect(&deck,&Playback::positionChanged,&studio,[&]{
                    if (advanced<0 && deck.position()>at+10 && deck.playing()) advanced=timer.nsecsElapsed();
                });
                timer.start(); deck.toggle();
                QTRY_VERIFY_WITH_TIMEOUT(advanced>=0,5000);
                disconnect(change);
                qInfo().noquote()<<"UNPAUSE"<<tag<<"time"<<at<<"after"<<advanced/1.e6<<"ms";
                QVERIFY(deck.position()<at+1100);
                deck.pause();
                QTRY_VERIFY_WITH_TIMEOUT(!deck.seeking(),4000);
                trace.memory("resume-"+tag);
                deck.seek(250); trace.settle(300);
            };
            still(0,"initial");
            still(4740,"short");
            still(4740,"middle");
            still(4740,"pointer");
            shelf.clear(); trace.settle(1960);
            QVERIFY(!deck.ready()); QVERIFY(deck.findChildren<ClipPlayer*>().isEmpty());
            trace.memory("cleared"); healthy(studio);
            return;
        }
        trace.measure("open-editor",[&]{QMetaObject::invokeMethod(scene,"libraryAction",Q_ARG(QVariant,QVariant("open")));},575);
        QCOMPARE(scene->property("page").toInt(),3);
        trace.settle(480);
        play("editor");
        QVERIFY(QMetaObject::invokeMethod(scene,"viewMedia",Q_ARG(QVariant,QVariant(false))));
        QVERIFY(visual(scene,"viewer"));
        trace.settle(560); deck.pause(); deck.seek(400); trace.settle(400);
        play("full");
        QVERIFY(QMetaObject::invokeMethod(scene,"exitMedia"));
        QTest::qWait(320);
        // A single click after a pause dispatches the real seek right away,
        // with early visual feedback on codecs that take longer than a frame.
        QTRY_VERIFY_WITH_TIMEOUT(!deck.seeking() && !deck.showingSample(),3000);
        const auto initial=deck.frame().cacheKey();
        ticks.clear(); clock.restart();
        deck.seek(4740); deck.finishSeek();
        QTRY_VERIFY_WITH_TIMEOUT(!deck.seeking() && !deck.showingSample() && !ticks.empty() && deck.frame().cacheKey()!=initial,3000);
        QCOMPARE(deck.position(),4740);
        qInfo()<<"JUMP first feedback"<<ticks.front()/1.e6<<"ms exact"<<ticks.back()/1.e6<<"ms";
        trace.settle(125);
        // Repeated seeks must converge to the last one and let go of prior jobs.
        ticks.clear(); clock.restart();
        for (int i=0;i<32;++i) {
            deck.seek(50+(i*481)%5000);
            trace.settle(11);
        }
        const auto last=deck.frame().cacheKey();
        const auto requested=clock.nsecsElapsed();
        deck.seek(5740); deck.finishSeek();
        QTRY_VERIFY_WITH_TIMEOUT(!deck.seeking() && !deck.showingSample() && deck.hasFrame() && deck.frame().cacheKey()!=last,3000);
        qInfo()<<"SCRUB"<<"32 moves"<<ticks.size()<<"images, final frame after"<<(ticks.back()-requested)/1.e6<<"ms";
        QCOMPARE(deck.position(),5740);
        // Time until the playhead actually advances. A new copy of the
        // paused frame is not a new moment in the recording.
        QElapsedTimer restart;
        qint64 advanced=-1;
        const auto observer=connect(&deck,&Playback::positionChanged,&studio,[&]{
            if (advanced<0 && deck.position()>5750 && deck.playing()) advanced=restart.nsecsElapsed();
        });
        restart.start(); deck.toggle();
        QTRY_VERIFY_WITH_TIMEOUT(advanced>=0,4000);
        disconnect(observer);
        qInfo()<<"RESUME after jump"<<advanced/1.e6<<"ms";
        deck.pause();
        QTRY_VERIFY_WITH_TIMEOUT(!deck.seeking(),3500);
        ticks.clear(); clock.restart();
        deck.seek(0); trace.settle(280);
        for (int i=1;i<=38;++i) { deck.seek(i*41); trace.settle(12); }
        const auto fine=clock.nsecsElapsed();
        deck.seek(1605);
        QTRY_VERIFY_WITH_TIMEOUT(!deck.seeking() && !deck.showingSample() && !ticks.empty() && ticks.back()>=fine,3500);
        qInfo()<<"FINE SCRUB"<<"38 moves"<<ticks.size()<<"images, final frame after"<<(ticks.back()-fine)/1.e6<<"ms";
        QCOMPARE(deck.position(),1605);
        trace.settle(125);
        const auto reverse=[&](int origin,const char* tag) {
            deck.seek(origin);
            QTRY_VERIFY_WITH_TIMEOUT(!deck.seeking() && !deck.showingSample(),3000);
            trace.settle(185);
            ticks.clear(); clock.restart();
            for (int i=1;i<=38;++i) {
                deck.seek(origin-i*41);
                trace.settle(12);
                QCOMPARE(deck.position(),origin-i*41);
            }
            const auto responses=ticks.size();
            const auto end=clock.nsecsElapsed();
            const int finalTime=origin-1599;
            deck.seek(finalTime); deck.finishSeek();
            QTRY_VERIFY_WITH_TIMEOUT(!deck.seeking() && !deck.showingSample() && !ticks.empty() && ticks.back()>=end,3500);
            qInfo()<<"REVERSE SCRUB"<<tag<<"38 moves"<<responses<<"images, final frame after"<<(ticks.back()-end)/1.e6<<"ms";
            QCOMPARE(deck.position(),finalTime);
        };
        reverse(1610,"recent");
        reverse(5845,"new");
        disconnect(measured); healthy(studio);
        QVERIFY(QMetaObject::invokeMethod(scene,"clear"));
        QCOMPARE(scene->property("page").toInt(),0);
        shelf.clear();
        trace.settle(1850);
        QVERIFY(!deck.ready()); healthy(studio);
        QTRY_VERIFY_WITH_TIMEOUT(deck.findChildren<ClipPlayer*>().isEmpty(),2000);
        trace.memory("video-released");
        if (qEnvironmentVariableIsSet("CLIPSAPP_QA_MEMORY")) {
            trace.settle(3350); trace.memory("quiet");
            const int count=qBound(3,qEnvironmentVariableIntValue("CLIPSAPP_QA_CYCLES"),1200);
            const int hideEvery=qMax(0,qEnvironmentVariableIntValue("CLIPSAPP_QA_HIDE_EVERY"));
            const int probeInterval=qEnvironmentVariableIntValue("CLIPSAPP_QA_INTERVAL");
            const auto actions=qgetenv("CLIPSAPP_QA_ACTIONS");
            const auto extraIdle=qBound(0,qEnvironmentVariableIntValue("CLIPSAPP_QA_EXTRA_IDLE"),60000);
            const auto probeEvery=qBound(1,qEnvironmentVariableIntValue("CLIPSAPP_QA_EVERY"),300);
            const int window=qEnvironmentVariableIntValue("CLIPSAPP_QA_SHORT_RUN")?450:1950;
            const bool exact=qEnvironmentVariableIsSet("CLIPSAPP_QA_FRAME_CLOCK");
            const bool fresh=qEnvironmentVariableIsSet("CLIPSAPP_QA_FRESH");
            for (int i=0;i<count;++i) {
                if (exact) {
                    // For a fresh selection, forget the retained position and
                    // frame as when switching files. The cache on disk stays warm.
                    if (fresh) deck.stop();
                    // Distinguish the first submitted UI frame from the first
                    // decoded picture. QtTest polling can itself add 10 ms gaps.
                    QEventLoop loading;
                    QTimer deadline;
                    deadline.setSingleShot(true);
                    connect(&deadline,&QTimer::timeout,&loading,&QEventLoop::quit);
                    qint64 picture=-1;
                    connect(&deck,&Playback::frameChanged,&loading,[&]{
                        if (picture<0 && deck.hasFrame()) picture=clock.nsecsElapsed();
                        if (picture>=0 && deck.ready()) loading.quit();
                    });
                    connect(&deck,&Playback::statusChanged,&loading,[&]{
                        if (picture>=0 && deck.ready()) loading.quit();
                    });
                    deadline.start(3000);
                    trace.startAction(); clock.restart();
                    shelf.select(file);
                    if (picture<0 || !deck.ready()) loading.exec();
                    QVERIFY(picture>=0 && deck.ready() && deck.hasFrame());
                    const auto transport=clock.nsecsElapsed();
                    qInfo().noquote()<<"DECODE"<<i<<"picture-ms"<<picture/1.e6;
                    qInfo().noquote()<<"TRANSPORT"<<i<<"loaded-ms"<<transport/1.e6;
                    if (fresh) {
                        QCOMPARE(deck.position(),0);
                        QCOMPARE(deck.path(),file);
                        QVERIFY(!deck.frame().isNull());
                    }
                    trace.settle(80);
                } else {
                    trace.startAction(); clock.restart();
                    shelf.select(file);
                    QTRY_VERIFY_WITH_TIMEOUT(deck.ready(),3000);
                }
                trace.endAction("select-"+QString::number(i));
                trace.startAction();
                QVERIFY(QMetaObject::invokeMethod(scene,"libraryAction",Q_ARG(QVariant,QVariant("open"))));
                trace.settle(720);
                trace.endAction("editor-"+QString::number(i));
                trace.startAction();
                QVERIFY(QMetaObject::invokeMethod(scene,"viewMedia",Q_ARG(QVariant,QVariant(false))));
                trace.settle(250); trace.endAction("viewer-"+QString::number(i));
                int frames=0;
                const auto pulse=connect(&deck,&Playback::frameChanged,&studio,[&]{++frames;});
                clock.restart();
                if (!deck.playing()) deck.toggle();
                trace.settle(window);
                const auto elapsed=clock.nsecsElapsed()/1.e6;
                disconnect(pulse);
                qInfo().noquote()<<"PLAYBACK"<<i<<"count"<<frames<<"wall-ms"<<elapsed;
                trace.memory("again-"+QString::number(i));
                QVERIFY(QMetaObject::invokeMethod(scene,"exitMedia"));
                QVERIFY(QMetaObject::invokeMethod(scene,"clear"));
                shelf.clear(); trace.settle(1750);
                QTRY_VERIFY_WITH_TIMEOUT(deck.findChildren<ClipPlayer*>().isEmpty(),2000);
                const auto name="closed-"+QString::number(i);
                if (i==0 || !((i+1)%10)) liveObjects(studio,name);
                trace.memory(name);
                if (probeInterval>0 && (i+1)%probeInterval==0) {
                    for (const char probe:actions) memoryProbe(studio,name,probe);
                    trace.settle(400); trace.memory("action-"+QString::number(i));
                }
                if (extraIdle && !((i+1)%probeEvery)) {
                    trace.settle(extraIdle);
                    const auto spot=QString("idle-%1").arg(i);
                    liveObjects(studio,spot);
                    trace.memory(spot);
                }
                if (hideEvery && !((i+1)%hideEvery)) {
                    // Simulate time in the tray without forcing any cache
                    // release. Keep thumbnail and catalogue state intact.
                    studio.hide(); trace.settle(2400);
                    const auto hidden="tray-"+QString::number(i);
                    liveObjects(studio,hidden); trace.memory(hidden);
                    studio.show(); QTRY_VERIFY_WITH_TIMEOUT(studio.isExposed(),2000);
                    trace.settle(1300);
                    const auto back="resume-"+QString::number(i);
                    liveObjects(studio,back); trace.memory(back);
                    QVERIFY(deck.findChildren<ClipPlayer*>().isEmpty());
                }
            }
            checkRetention(studio,count);
            studio.hide(); trace.settle(2400); trace.memory("hidden");
            studio.show(); trace.settle(1100); trace.memory("restored");
            healthy(studio);
        }
        deck.stop(true);
        // Same clip, full image and a crop, including odd output dimensions.
        // Confirm that both the video processor and its CPU fallback agree.
        ClipReader check(file,true);
        std::atomic_bool stop{false};
        const auto read=[&](FrameOutput output){
            check.setFrameOutput(output);
            check.seek(640); check.readUntil(641,stop,true,-1,640);
            return check.frameAt(640);
        };
        for (const auto& data : std::vector<FrameOutput>{{{640,360},{},true},{{880,495},{},true},{{400,402},{384,128,750,708},true}}) {
            auto accelerated=data; accelerated.scaleOnDevice=true;
            const auto reference=read(data);
            const auto result=read(accelerated);
            QVERIFY(!reference.isNull()); QCOMPARE(result.size(),reference.size());
            double total=0;
            for (int y=0;y<result.height();++y) for (int x=0;x<result.width();++x) {
                const auto a=reference.pixel(x,y), b=result.pixel(x,y);
                total+=std::abs(qRed(a)-qRed(b))+std::abs(qGreen(a)-qGreen(b))+std::abs(qBlue(a)-qBlue(b));
            }
            const auto diff=total/(3.*result.width()*result.height());
            qInfo()<<"SCALE"<<result.size()<<"device"<<check.scaledOnDevice()<<"mean-difference"<<diff;
            QVERIFY(diff<9.);
        }
    }
    void metrics() {
        if (!qEnvironmentVariableIsSet("CLIPSAPP_QUICK_METRICS")) return;
        QTemporaryDir directory; QVERIFY(directory.isValid());
        const auto configPath=directory.filePath("config"); ConfigStore store(configPath);
        auto config=AppConfig::defaults(); config.clipsView="grid"; config.libraryPath=directory.filePath("library"); config.motion=1;
        QString error; QVERIFY(QDir().mkpath(config.libraryPath)); QVERIFY(store.save(config,error));
        const auto media=directory.filePath("tiny.mp4");
        QVERIFY(sample(media,true));
        const auto date=QDateTime(QDate::currentDate().addDays(-1),QTime(23,30));
        for (int i=0;i<512;++i) {
            const auto path=config.libraryPath+QString("/Partie %1.mp4").arg(i,3,10,QLatin1Char('0'));
            QVERIFY(QFile::copy(media,path));
            QFile file(path); QVERIFY(file.open(QIODevice::ReadWrite));
            QVERIFY(file.setFileTime(date.addSecs(-i),QFileDevice::FileModificationTime));
        }
        QuickMetrics trace;
        trace.memory("before-window");
        Studio studio(configPath,true);
        // A completely off-desktop window may be occluded by Windows. The
        // bottom corner straddles the desktop without focus or input.
        const auto room=studio.screen()->availableGeometry();
        studio.setFlag(Qt::WindowTransparentForInput);
        studio.setPosition(room.topLeft()-QPoint(studio.width()-2,studio.height()-2));
        trace.attach(studio);
        trace.measure("initialize",[&] { studio.initialize(); memoryReference(studio); studio.show(); },1300);
        QVERIFY(studio.rootObject());
        auto& shelf=studio.clips();
        QTRY_COMPARE_WITH_TIMEOUT(shelf.count(),512,5000);
        auto* const scene=studio.rootObject()->findChild<QQuickItem*>("scene"); QVERIFY(scene);
        qInfo()<<"DEVICE"<<studio.screen()->refreshRate()<<"Hz"<<studio.size()<<"exposed"<<studio.isExposed()<<"API"<<studio.smokeReport()["graphicsApi"].toInt();
        QVERIFY2(studio.isExposed(),"The test window is occluded. Frame times cannot be measured.");
        QTRY_VERIFY_WITH_TIMEOUT(shelf.at(7)->duration()>0,6000);
        trace.settle(1700);
        trace.memory("idle-512");
        const int sweeps=qBound(0,qEnvironmentVariableIntValue("CLIPSAPP_QA_BROWSE"),60);
        if (sweeps) {
            QSignalSpy cleaned(&studio,&Studio::memoryReclaimed);
            // Exercise the real pooled delegates and thumbnail workers,
            // not just the first viewport of a 512-file catalogue.
            for (int pass=0;pass<sweeps;++pass) {
                const bool grid=(pass%2)==0, forward=(pass%4==0 || pass%4==3);
                shelf.setGrid(grid);
                trace.settle(470);
                auto* rows=visual(scene,"clip-rows"); QVERIFY(rows);
                const auto mark=[&](const QString& name){
                    const auto label=name+QString::number(pass);
                    liveObjects(studio,label); trace.memory(label);
                };
                const auto toEnd=[&](bool end) {
                    return QMetaObject::invokeMethod(rows,end?"positionViewAtEnd":"positionViewAtBeginning");
                };
                QVERIFY(toEnd(!forward)); trace.settle(160);
                const int hops=qBound(1,int(rows->property("contentHeight").toDouble()/(rows->height()*.65)),200);
                for (int i=1;i<hops;++i) {
                    const auto first=rows->property("originY").toDouble();
                    const auto span=rows->property("contentHeight").toDouble()-rows->height();
                    QVERIFY(span>0);
                    const auto position=double(forward?i:hops-i)/hops;
                    QVERIFY(rows->setProperty("contentY",first+span*position));
                    trace.settle(110);
                }
                QVERIFY(toEnd(forward));
                QTRY_VERIFY_WITH_TIMEOUT(shelf.at(forward?511:0)->duration()>0,8000);
                trace.settle(480);
                mark(grid?"grid-":"list-");
                // No clip selection or video reader should survive scrolling.
                QVERIFY(studio.player().findChildren<ClipPlayer*>().isEmpty());
                healthy(studio);
            }
            trace.settle(4500); liveObjects(studio,"browsed"); trace.memory("browsed");
            qInfo()<<"CLEANED BROWSING"<<cleaned.count();
#ifdef Q_OS_WIN
            if (qEnvironmentVariableIsSet("CLIPSAPP_QA_BEFORE")) QCOMPARE(cleaned.count(),0);
            else {
                QVERIFY(!cleaned.isEmpty());
                for (const auto& values:std::as_const(cleaned)) QVERIFY(values.first().toBool());
            }
#endif
            trace.measure("still",[]{},1250);
            studio.hide(); trace.settle(2400); trace.memory("hidden");
            studio.show(); trace.settle(1400); trace.memory("restored");
            healthy(studio);
            return;
        }
        if (qEnvironmentVariableIsSet("CLIPSAPP_QA_PAGES")) {
            bufferMemory();
            healthy(studio);
            return;
        }
        trace.measure("idle",[]{},1250);
        const auto a=shelf.at(0)->path(),b=shelf.at(1)->path();
        trace.measure("single",[&]{shelf.select(a);},315);
        QTRY_VERIFY_WITH_TIMEOUT(studio.player().ready(),4000);
        trace.memory("preview");
        const int interactions=qBound(6,qEnvironmentVariableIntValue("CLIPSAPP_QA_SELECTIONS"),120);
        for (int i=0;i<interactions;++i) {
            trace.measure("multiple-"+QString::number(i),[&]{shelf.select(b,true);},430);
            trace.measure("return-"+QString::number(i),[&]{shelf.select(b,true);},317);
        }
        studio.player().seek(1080);
        trace.settle(280);
        const auto lastFrame=studio.player().frame();
        QVERIFY(!lastFrame.isNull());
        trace.measure("multiple-long",[&]{shelf.select(b,true);},470);
        trace.settle(1400);
        QVERIFY(!studio.player().ready());
        QCOMPARE(studio.player().frame().cacheKey(),lastFrame.cacheKey());
        trace.memory("decoder-released");
        trace.measure("return-long",[&]{shelf.select(b,true);},430);
        QTRY_VERIFY_WITH_TIMEOUT(studio.player().ready(),3000);
        QCOMPARE(studio.player().position(),1080);
        QCOMPARE(studio.player().frame(),lastFrame);
        trace.measure("load-next",[&]{shelf.select(b);},270);
        QTRY_VERIFY_WITH_TIMEOUT(studio.player().ready(),3000);
        trace.measure("play",[&]{studio.player().toggle();},1350);
        QVERIFY(studio.player().position()>600);
        trace.memory("playing");
        studio.player().pause();
        trace.settle(350);
        trace.measure("open-editor",[&]{QMetaObject::invokeMethod(scene,"libraryAction",Q_ARG(QVariant,QVariant("open")));},475);
        QCOMPARE(scene->property("page").toInt(),3);
        trace.settle(450); trace.memory("editing");
        const auto go=[&](int page,int detail=0) {
            QMetaObject::invokeMethod(scene,"go",Q_ARG(QVariant,QVariant(page)),Q_ARG(QVariant,QVariant(detail)),Q_ARG(QVariant,QVariant(false)));
        };
        trace.measure("back",[&]{go(0);},520);
        QCOMPARE(scene->property("page").toInt(),0);
        shelf.clear(); trace.settle(450);
        for (int i=0;i<2;++i) {
            for (const int page : {2,5,6,26,0}) {
                const auto id=QList<int>{0,2,5,6,26}.indexOf(page);
                auto* nav=visual(scene,"nav-"+QString::number(id)); QVERIFY(nav);
                const QPoint pressAt=centre(nav);
                if (i) {
                    QTest::mousePress(&studio,Qt::LeftButton,Qt::NoModifier,pressAt);
                    trace.settle(58);
                }
                trace.measure(QString("tab-%1-%2").arg(i).arg(page),[&]{
                    if (i) QTest::mouseRelease(&studio,Qt::LeftButton,Qt::NoModifier,pressAt);
                    else go(page);
                },475);
                QCOMPARE(scene->property("page").toInt(),page);
            }
        }
        trace.settle(1600); trace.memory("after-tabs");
        const int repeats=qBound(0,qEnvironmentVariableIntValue("CLIPSAPP_QA_CYCLES"),60);
        for (int i=0;i<repeats;++i) {
            for (int page:{2,5,6,26,0}) {
                go(page,page==6?i%5:0);
                trace.settle(475);
                QCOMPARE(scene->property("page").toInt(),page);
            }
            trace.settle(350); trace.memory("tabs-"+QString::number(i));
        }
        checkRetention(studio,repeats);
        trace.measure("idle-again",[]{},1300);
        studio.hide(); trace.settle(2200); trace.memory("hidden");
        trace.measure("idle-hidden",[]{},1000);
        studio.show(); trace.settle(970); trace.memory("restored");
        healthy(studio);
    }
    void durationOrderingDoesNotDecodeThumbnails() {
        QTemporaryDir root; QVERIFY(root.isValid());
        const auto folder=root.filePath("Clips"); QVERIFY(QDir().mkpath(folder));
        const auto shortClip=root.filePath("short.mp4"),longClip=root.filePath("long.mp4");
        QVERIFY(sample(shortClip,true)); QVERIFY(sample(longClip));
        for (int i=0;i<75;++i)
            QVERIFY(QFile::copy(i%7?shortClip:longClip,folder+QString("/Vidéo %1.mp4").arg(i)));
        const auto files=scanLibrary(folder).clips;
        QCOMPARE(files.size(),75);
        Index index(root.filePath("config"));
        Shelf shelf(index,false,this);
        shelf.replace(files);
        const auto keep=shelf.at(25);
        shelf.select(keep->path());
        PackingList compressor(shelf,this);
        compressor.open();
        const auto first=[&] { return qvariant_cast<MediaItem*>(compressor.data(compressor.index(0),Qt::UserRole+1)); };
        QCOMPARE(first(),keep);
        compressor.toggle(0); QVERIFY(!compressor.chosen()); QCOMPARE(first(),keep);
        compressor.toggle(0); QCOMPARE(compressor.chosen(),1);
        compressor.sort(1);
        auto allIndexed=[&]{
            return std::all_of(shelf.all().cbegin(),shelf.all().cend(),[](const auto* item){return item->duration()>0;});
        };
        QTRY_VERIFY_WITH_TIMEOUT(allIndexed(),8000);
        QTRY_VERIFY_WITH_TIMEOUT(first() && first()->duration()>=29000,3000);
        compressor.sort(1);
        QVERIFY(first()->duration()<3000);
        QCOMPARE(compressor.selection(),QStringList{keep->path()});
        compressor.close();
        shelf.sortBy(3,false);
        QCOMPARE(shelf.count(),75);
        QVERIFY(shelf.at(0)->duration()<3000); QVERIFY(shelf.at(74)->duration()>=29000);
        for (int i=1;i<75;++i) QVERIFY(shelf.at(i-1)->duration()<=shelf.at(i)->duration());
        shelf.sortBy(3,true); QVERIFY(shelf.at(0)->duration()>=29000);
        QCOMPARE(shelf.single(),keep);
        for (const auto* item:shelf.all()) {
            QVERIFY(!index.cache.resident(item->key));
            QVERIFY(index.cache.storedPath(item->key).isEmpty());
        }
    }
    void sparseMonths() {
        QTemporaryDir root; QVERIFY(root.isValid());
        Index catalog(root.path());
        Shelf shelf(catalog,false,this);
        const auto now=QDateTime::currentDateTime();
        const int year=now.date().year()-2;
        const QTime time(17,30);
        const auto old=QDateTime(QDate(year,12,26),time);
        QList<ClipEntry> files{{"today","Session","Jeu","MP4",1000,now},
                               {"yesterday","Session","Jeu","MP4",1000,now.addDays(-1)}};
        for (int i=0;i<5;++i)
            files.append({QString::number(i),"Partie","Jeu","MP4",1000,old.addDays(-5*i)});
        files.append({"nov","Autre mois","Jeu","MP4",1000,old.addMonths(-1)});
        files.append({"past","Autre année","Jeu","MP4",1000,old.addYears(-1)});
        shelf.replace(files);
        auto heading=[&](int row){return shelf.data(shelf.index(row),Shelf::Heading).toString();};
        QCOMPARE(shelf.count(),9);
        QCOMPARE(shelf.rowCount(),6);
        QCOMPARE(heading(1),QString("Hier"));
        QCOMPARE(heading(2),QString("Décembre %1").arg(year));
        QCOMPARE(shelf.data(shelf.index(2),Shelf::GroupSize).toInt(),5);
        QCOMPARE(shelf.data(shelf.index(2),Shelf::Cells).toList().size(),4);
        QVERIFY(heading(3).isEmpty());
        QVERIFY(heading(4).startsWith("Novembre "));
        QCOMPARE(heading(5),QString("Décembre %1").arg(year-1));
        QVERIFY(shelf.at(1)->cardDate.isEmpty());
        QVERIFY(shelf.at(2)->details()["cardDate"].toString().startsWith("26 déc"));
        shelf.select("0"); shelf.step(Qt::Key_Down,false);
        QCOMPARE(shelf.single()->path(),QString("4"));
        shelf.setGrid(false); QCOMPARE(shelf.rowCount(),9);
        shelf.setGrid(true); shelf.sortBy(0,false);
        QCOMPARE(shelf.rowOf("4"),2);
        QCOMPARE(shelf.single()->path(),QString("4"));
        shelf.show("yesterday"); QCOMPARE(shelf.count(),1);
    }
    void stableSelection() {
        QTemporaryDir root;
        Index index(root.path());
        Shelf shelf(index,false,this);
        auto now = QDateTime::currentDateTime();
        shelf.replace({{"a","Défense","ARC Raiders","MP4",1000,now},{"b","Retour","Fortnite","MOV",2000,now.addDays(-1)}});
        QCOMPARE(shelf.count(),2);
        shelf.step(Qt::Key_Right,false);
        QCOMPARE(shelf.single()->path(),QString("a"));
        shelf.step(Qt::Key_Down,true);
        QCOMPARE(shelf.selection().size(),2);
        shelf.step(Qt::Key_Up,true);
        QCOMPARE(shelf.single()->path(),QString("a"));
        shelf.select("a");
        auto* const selected = shelf.single();
        QVERIFY(selected);
        shelf.select("b",true);
        QCOMPARE(shelf.selection().size(),2);
        QVERIFY(!shelf.single());
        shelf.setGrid(false);
        shelf.select("b",true);
        QCOMPARE(shelf.single(),selected);
        shelf.setQuery("defense");
        QCOMPARE(shelf.count(),1);
        QCOMPARE(shelf.single(),selected);
        shelf.setQuery("retour");
        QVERIFY(shelf.selection().isEmpty());
        QCOMPARE(shelf.count(),1);
        shelf.resetFilters();
        shelf.setPeriod(1);
        QCOMPARE(shelf.count(),1); QCOMPARE(shelf.at(0)->path(),QString("a"));
        shelf.show("game","Fortnite");
        QCOMPARE(shelf.count(),0);
        shelf.setPeriod(2);
        QCOMPARE(shelf.count(),1); QCOMPARE(shelf.at(0)->path(),QString("b"));
        shelf.show("all"); QCOMPARE(shelf.count(),2);
        shelf.setPeriod(3); QCOMPARE(shelf.count(),2);
        shelf.setPeriod(4); QCOMPARE(shelf.count(),2);
        shelf.show("yesterday"); QCOMPARE(shelf.count(),1);
        shelf.setPeriod(0); QCOMPARE(shelf.count(),2);
    }
};
QTEST_MAIN(QuickTests)
#include "quick_tests.moc"
