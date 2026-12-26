#include "SessionEvidence.h"
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <cmath>
#include <limits>

namespace {
constexpr int maxTrains=48, maxObservations=200, maxStations=256;
QString clean(QString s, int maximum) {
    s=s.trimmed();
    QString text;
    for(qsizetype i=0;i<s.size()&&text.size()<maximum;++i){
        const auto first=s.at(i);
        if(first.isLowSurrogate())continue;
        if(first.isHighSurrogate()){
            if(i+1>=s.size()||!s.at(i+1).isLowSurrogate())continue;
            const auto second=s.at(++i);
            const auto cat=QChar::category(QChar::surrogateToUcs4(first,second));
            if(cat==QChar::Other_Control||cat==QChar::Other_Format)continue;
            if(text.size()+2>maximum)break;
            text.append(first);text.append(second);
        }else if(first.category()!=QChar::Other_Control&&first.category()!=QChar::Other_Format){
            text.append(first);
        }
    }
    return text.trimmed();
}
QString timeText(const QString& s) {
    const auto t=clean(s,32);
    static const QRegularExpression reg(QStringLiteral("[0-9]"));
    return t.contains(reg)?t:QString();
}
bool ordinaryDirectory(const QString& path) {
    const QFileInfo f(path);
    if(!f.isDir()||f.isSymLink()||!f.isAbsolute())return false;
#ifdef Q_OS_WIN
    return QDir::cleanPath(f.canonicalFilePath()).compare(path,Qt::CaseInsensitive)==0;
#else
    return QDir::cleanPath(f.canonicalFilePath())==path;
#endif
}
}

SessionEvidence::SessionEvidence() {
    clock.start();
    session=qEnvironmentVariable("RRS_NG_REPORT_ID");
    const auto requested=QDir::fromNativeSeparators(qEnvironmentVariable("RRS_NG_REPORT_DIR"));
    static const QRegularExpression idPattern(QStringLiteral("\\A[0-9a-f]{32}\\z"));
    if(session.size()!=32||!idPattern.match(session).hasMatch()||requested.isEmpty()||!QDir::isAbsolutePath(requested))return;
    directory=QDir::cleanPath(requested);
    if(!ordinaryDirectory(directory))return;

    const bool modeSupplied=qEnvironmentVariableIsSet("RRS_NG_REPORT_MODE");
    const auto mode=qEnvironmentVariable("RRS_NG_REPORT_MODE");
    const bool rating=!modeSupplied||mode==QStringLiteral("rating");
    const bool personal=mode==QStringLiteral("personal");
    if(!rating&&!personal)return;
    const bool gameModeSupplied=qEnvironmentVariableIsSet("RRS_NG_GAME_MODE");
    gameMode=qEnvironmentVariable("RRS_NG_GAME_MODE");
    if(gameMode!=QStringLiteral("offline")&&gameMode!=QStringLiteral("online")){
        if(modeSupplied||gameModeSupplied)return;
        gameMode.clear();
    }
    const QDir output(directory);
    const auto report=output.filePath(QStringLiteral("report.json"));
    const auto stats=output.filePath(QStringLiteral("stats.json"));
    const QFileInfo existingReport(report),existingStats(stats);
    if(existingReport.exists()||existingReport.isSymLink()||
       existingStats.exists()||existingStats.isSymLink())return;
    if(rating){
        path=report;
        server=clean(qEnvironmentVariable("RRS_NG_SERVER_LABEL"),120);
        route=clean(qEnvironmentVariable("RRS_NG_ROUTE_NAME"),120);
    }
    if(!gameMode.isEmpty())statsPath=stats;
    save(false);
}

void SessionEvidence::sample(bool connected, int control, quint64 positions, double speedMps,
                             const QString& train, const QString& model,EvidenceDrivingMode mode) {
    if(!enabled())return;
    const auto now=clock.elapsed();
    if(now>=nextConsentCheck){
        nextConsentCheck=now+200;
        if(stopRequested())return;
    }
    const bool newPosition=positions!=0&&positions!=posSequence;
    const bool consecutivePosition=newPosition&&positions==posSequence+1;
    const qint64 positionDelta=positionTime<0?0:now-positionTime;
    if(newPosition){posSequence=positions;positionTime=now;}
    const bool freshConnected=connected&&positionTime>=0&&now-positionTime<=1500;
    if(!freshConnected||control<0){control=-1;mode=EvidenceDrivingMode::Unknown;}
    const auto delta=previousTime<0?0:now-previousTime;
    const bool timedSegment=delta>0&&delta<=1000;
    if(freshConnected&&previousConnected&&timedSegment)connectedMs+=delta;
    currentTrain=control<0||!ratingEnabled()?QString():clean(train,40);
    const bool admissibleSpeed=speedMps>=0.0&&speedMps<=130.0;
    if(control>=0&&control==previousControl&&currentTrain==previousTrain&&timedSegment){
        controlledMs+=delta;
        const auto bucket=static_cast<size_t>(mode==previousMode?mode:EvidenceDrivingMode::Unknown);
        modeControlledMs[bucket]+=delta;pendingMovingMs[bucket]+=delta;
        // Count only consecutive plausible physical readings; large jumps or
        // motion during a gap are not integrated. Distance is a real-time estimate.
        if(consecutivePosition&&positionDelta>0&&positionDelta<=1000&&admissibleSpeed&&previousSpeed>=0.0&&
           std::abs(speedMps-previousSpeed)<=2.0+20.0*positionDelta/1000.0){
            if(speedMps>=0.25&&previousSpeed>=0.25){
                for(size_t i=0;i<modeMovingMs.size();++i){modeMovingMs[i]+=pendingMovingMs[i];movingMs+=pendingMovingMs[i];}
                distanceM+=(speedMps+previousSpeed)*0.5*positionDelta/1000.0;
            }
        }
    }
    const bool controlChanged=control!=previousControl||currentTrain!=previousTrain||delta>1000;
    if(newPosition||controlChanged)pendingMovingMs.fill(0);
    previousMode=mode;
    if(controlChanged){
        baseline.clear();baselined=false;nextTimetable=now;previousEpkCab=-1;previousEpkState=-1;
    }
    if(!connected)positionTime=-1;
    previousTime=now;previousControl=control;previousConnected=freshConnected;
    if(control<0||controlChanged||!admissibleSpeed)previousSpeed=-1.0;
    if(newPosition&&control>=0&&admissibleSpeed)previousSpeed=speedMps;
    previousTrain=currentTrain;
    sampleTimetable=false;
    if(ratingEnabled()&&control>=0&&now>=nextTimetable){
        nextTimetable=now+1000;sampleTimetable=true;
        const auto m=clean(model,80);
        if(!currentTrain.isEmpty()&&!m.isEmpty()&&trainList.size()<maxTrains){
            bool found=false;
            for(const auto item:trainList){
                const auto t=item.toObject();
                if(t.value("train_number").toString()==currentTrain&&t.value("model").toString()==m){found=true;break;}
            }
            if(!found)trainList.append(QJsonObject{{"train_number",currentTrain},{"model",m}});
        }
    }
    if(now>=nextSnapshot)save(false);
}

void SessionEvidence::timetable(const autopilot_timetable_t& data) {
    if(!sampleTimetable||currentTrain.isEmpty()||data.stations.empty()||stopRequested())return;
    sampleTimetable=false;
    // A previous driver's facts are present in the timetable when taking control.
    // Baseline them instead of attributing them to this session.
    for(size_t i=0;i<data.stations.size()&&i<maxStations;++i){
        const auto& s=data.stations[i];const auto name=clean(s.name,100);
        if(name.isEmpty())continue;
        const auto actualA=timeText(s.fact_arr_time),actualD=timeText(s.fact_dep_time);
        const auto plannedA=timeText(s.arr_time),plannedD=timeText(s.dep_time);
        for(int side=0;side<2;++side){
            const auto actual=side?actualD:actualA;if(actual.isEmpty())continue;
            const auto key=QString::number(i)+":"+name+":"+QString::number(side);
            const auto original=baseline.constFind(key);
            if(original!=baseline.constEnd())continue;
            if(baseline.size()>=maxStations*2)break;
            baseline.insert(key,actual);
            if(!baselined||observations.size()>=maxObservations)continue;
            QJsonObject observation{{"type",side?"station_departure":"station_arrival"},{"train_number",currentTrain},
                {"station",name},{"observed_at",QDateTime::currentDateTimeUtc().toString(Qt::ISODate)}};
            if(side){observation.insert("actual_departure",actual);if(!plannedD.isEmpty())observation.insert("planned_departure",plannedD);}
            else{observation.insert("actual_arrival",actual);if(!plannedA.isEmpty())observation.insert("planned_arrival",plannedA);}
            bool known=false;
            for(const auto& item:observations){
                const auto prior=item.toObject();
                if(prior.value("type")==observation.value("type")&&prior.value("station")==observation.value("station")&&
                   prior.value("train_number")==observation.value("train_number")&&
                   prior.value(side?"actual_departure":"actual_arrival")==QJsonValue(actual)){known=true;break;}
            }
            if(!known)observations.append(observation);
        }
    }
    baselined=true;
}

void SessionEvidence::epk(int cab,int state) {
    if(!enabled())return;
    if(previousControl<0){cab=-1;state=-1;}
    if(cab>=0&&state>=0)epkAvailable=true;
    const bool transition=cab>=0&&cab==previousEpkCab&&previousEpkState==0&&state==1;
    previousEpkCab=cab;previousEpkState=state;
    if(!transition||stopRequested())return;
    ++epkCount;
    if(!ratingEnabled()||currentTrain.isEmpty()||observations.size()>=maxObservations)return;
    observations.append(QJsonObject{{"type","epk_emergency_observed"},{"train_number",currentTrain},
        {"observed_at",QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)}});
}
bool SessionEvidence::stopRequested() {
    if(!enabled())return true;
    const QFileInfo stop(QDir(directory).filePath(QStringLiteral("stop-report")));
    if(!stop.exists()&&!stop.isSymLink())return false;
    path.clear();statsPath.clear();
    sampleTimetable=false;
    trainList=QJsonArray();observations=QJsonArray();baseline.clear();
    return true;
}

void SessionEvidence::finish(bool complete) { if(enabled())save(complete); }

void SessionEvidence::save(bool complete) {
    if(stopRequested())return;
    nextSnapshot=clock.elapsed()+15000;
    if(!ordinaryDirectory(directory))return;
    writeSummary(complete);
    if(!ratingEnabled()||QFileInfo(path).isSymLink())return;
    QJsonArray limits{
        "Client-side evidence only; not a trusted server proof. Session reports cannot be used to grant rating automatically.",
        "The server and route labels are supplied by the launcher and are not independently verified.",
        "Role, signal violations (SPAD) and driver identity are unverified and not recorded.",
        "Optional VL60k/VL60pk emergency EPK observations require existing native cab diagnostics and do not establish cause or a signal violation.",
        "Durations require explicit take-control or driving input and fresh matching server feedback and positions; gaps are excluded.",
        "Movement describes the observed vehicle, not proof of manual traction or exclusive control.",
        "Only new actual timetable values observed after taking control are included; not all trains provide a timetable.",
        "The report is bounded; missing entries do not prove a lack of activity.",
        "Distance is an estimate based on continuous plausible speed samples; gaps or jumps are excluded.",
        "Manual/autopilot categories require existing native VL60 cab diagnostics; absent or ambiguous mode telemetry remains unknown."
    };
    QJsonObject obj{{"schema","rrs.ng.session-evidence"},{"version",1},{"session_id",session},{"complete",complete},
        {"elapsed_seconds",clock.elapsed()/1000},{"controlled_seconds",controlledMs/1000},{"moving_seconds",movingMs/1000},
        {"server_label",server},{"trains",trainList},{"observations",observations},{"limitations",limits}};
    if(!route.isEmpty())obj.insert("route_name",route);
    if(!gameMode.isEmpty())obj.insert("game_mode",gameMode);
    obj.insert("connected_seconds",connectedMs/1000);
    obj.insert("distance_m",static_cast<qint64>(distanceM));
    appendModeCounters(obj);
    QByteArray bytes=QJsonDocument(obj).toJson(QJsonDocument::Compact);
    if(bytes.size()>46800){
        limits.append("Tail observations omitted to meet the 46800-byte report limit.");
        obj.insert("limitations",limits);
        auto included=observations;
        while(bytes.size()>46800&&!included.isEmpty()){
            included.removeLast();obj.insert("observations",included);
            bytes=QJsonDocument(obj).toJson(QJsonDocument::Compact);
        }
    }
    if(bytes.size()<=46800)writeJson(path,bytes);
}


void SessionEvidence::writeSummary(bool complete){
    if(statsPath.isEmpty())return;
    QJsonObject stats{{"schema","rrs.ng.personal-stats"},{"version",1},{"session_id",session},
        {"complete",complete},{"game_mode",gameMode},{"connected_seconds",connectedMs/1000},
        {"controlled_seconds",controlledMs/1000},{"moving_seconds",movingMs/1000},
        {"distance_m",static_cast<qint64>(distanceM)},{"epk_observations",epkCount},{"epk_observed",epkAvailable}};
    appendModeCounters(stats);
    const auto bytes=QJsonDocument(stats).toJson(QJsonDocument::Compact);
    if(bytes==lastSummaryBytes&&QFileInfo(statsPath).exists()&&!QFileInfo(statsPath).isSymLink())return;
    if(writeJson(statsPath,bytes))lastSummaryBytes=bytes;
}

void SessionEvidence::appendModeCounters(QJsonObject& json) const {
    static const char* controlledKeys[]={"unknown_control_seconds","manual_seconds","autopilot_seconds"};
    static const char* movingKeys[]={"unknown_moving_seconds","manual_moving_seconds","autopilot_moving_seconds"};
    for(size_t i=0;i<modeControlledMs.size();++i){
        json.insert(QLatin1String(controlledKeys[i]),modeControlledMs[i]/1000);
        json.insert(QLatin1String(movingKeys[i]),modeMovingMs[i]/1000);
    }
}
bool SessionEvidence::writeJson(const QString& target,const QByteArray& bytes){
    if(target.isEmpty()||stopRequested()||QFileInfo(target).isSymLink())return false;
    QSaveFile out(target);out.setDirectWriteFallback(false);
    if(!out.open(QIODevice::WriteOnly))return false;
    if(out.write(bytes)==bytes.size()&&!stopRequested())return out.commit();
    out.cancelWriting();return false;
}
