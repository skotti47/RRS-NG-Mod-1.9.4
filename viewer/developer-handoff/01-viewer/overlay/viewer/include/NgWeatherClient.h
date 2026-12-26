#pragma once
#include <QNetworkAccessManager>
#include <QNetworkRequest>
#include <QNetworkReply>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QElapsedTimer>
#include <QUrl>
#include <QUrlQuery>
#include <cmath>
#include <algorithm>
#include <optional>
#include "Logger.h"

// Network games discover the administered public weather snapshot by exact game endpoint.
// Legacy scoped read ticket still supported; no account/report credentials.
class NgWeatherClient {
public:
    struct State {
        qint64 revision=0,effective=0,issued=0,seed=0;
        int weather=0,rain=0,thunder=0,wind=0,season=0;
        bool haze=false;
    };
private:
    QNetworkAccessManager manager;
    QUrl url;
    QByteArray token,etag,body;
    QString session,expectedHost,expectedRoute;
    int expectedPort=0;
    QNetworkReply* reply=nullptr;
    QElapsedTimer clock;
    qint64 serverAt=0,monoAt=0,nextPoll=0,requestAt=0,expiry=0;
    bool enabled=false,good=false,received=false,automatic=false;
    std::optional<State> current,pending;
    qint64 appliedRevision=0;
    static bool integer(const QJsonValue& value,qint64 low,qint64 high,qint64& out) {
        if(!value.isDouble())return false;
        const double n=value.toDouble();
        if(!std::isfinite(n)||n<std::min(double(low),double(high))||n>double(high)||std::floor(n)!=n)return false;
        out=qint64(n);return true;
    }
    static bool readState(const QJsonObject& o,State& s) {
        qint64 w,r,t,wind,season=0;
        if(o.contains("season")&&!integer(o.value("season"),0,4,season))return false;
        if(!integer(o.value("revision"),1,9007199254740991LL,s.revision)||
           !integer(o.value("weather"),0,12,w)||!integer(o.value("rain"),0,10,r)||
           !integer(o.value("thunder"),0,10,t)||!integer(o.value("wind_x100"),0,120,wind)||
           !integer(o.value("issued_at_ms"),1,9007199254740991LL,s.issued)||
           !integer(o.value("effective_at_ms"),s.issued,9007199254740991LL,s.effective)||
           !integer(o.value("lightning_seed"),0,4294967295LL,s.seed)||
           !o.value("haze").isBool())return false;
        if((w==0&&wind!=0)||(w!=0&&w!=4&&w<10&&wind!=40)||((w==4||w>=10)&&wind!=120))return false;
        if((w<=3&&(r||t))||(w>=5&&w<=9&&(r==0||t!=0))||((w==4||w>=10)&&(r==0||t==0)))return false;
        s.weather=int(w);s.season=int(season);s.rain=int(r);s.thunder=int(t);s.wind=int(wind);s.haze=o.value("haze").toBool();return true;
    }
    qint64 estimatedServer()const {return serverAt+clock.elapsed()-monoAt;}
    void markFailure(){
        if(good)LOG_WARN("NG weather sync connection unavailable; retaining last state");
        good=false;
    }
    void clearSnapshot(){good=false;received=false;current.reset();pending.reset();appliedRevision=0;expiry=0;session.clear();etag.clear();}
    void finished(){
        QNetworkReply* r=reply;if(!r)return;
        body+=r->readAll();reply=nullptr;
        const int status=r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        bool timeOk=false;const qint64 server=r->rawHeader("X-RRS-Server-Time-Ms").toLongLong(&timeOk);
        const QByteArray newTag=r->rawHeader("ETag");
        bool valid=false;
        if(enabled&&timeOk&&server>1577836800000LL&&body.size()<=32768){
            const qint64 adjusted=server+std::clamp((clock.elapsed()-requestAt)/2,qint64(0),qint64(4000));
            if(status==304&&received){
                valid=true;serverAt=adjusted;monoAt=clock.elapsed();
            }else if(status==200&&r->error()==QNetworkReply::NoError){
                QJsonParseError err;
                auto doc=QJsonDocument::fromJson(body,&err);
                if(err.error==QJsonParseError::NoError&&doc.isObject()){
                    const auto obj=doc.object(),endpoint=obj.value("endpoint").toObject();
                    qint64 schema,port,expires;State a,b;
                    const bool pendingNull=obj.value("pending").isNull();
                    const auto incoming=obj.value("session_id").toString();
                    const bool epochChange=automatic&&incoming!=session;
                    const bool epochOk=automatic?QRegularExpression("^[0-9a-f]{32}$").match(incoming).hasMatch():incoming==session;
                    if(integer(obj.value("schema"),1,1,schema)&&epochOk&&
                       endpoint.value("host").toString().compare(expectedHost,Qt::CaseInsensitive)==0&&
                       integer(endpoint.value("port"),expectedPort,expectedPort,port)&&
                       endpoint.value("route").toString()==expectedRoute&&
                       integer(obj.value("expires_at_ms"),adjusted+1,9007199254740991LL,expires)&&
                       readState(obj.value("current").toObject(),a)&&a.effective<=adjusted+1000&&a.effective<expires&&
                       (pendingNull||(readState(obj.value("pending").toObject(),b)&&b.revision>a.revision&&b.effective>a.effective&&b.effective<expires))&&
                       (epochChange||a.revision>=appliedRevision||(!pendingNull&&b.revision>=appliedRevision))){
                        if(epochChange){clearSnapshot();session=incoming;}
                        current=a;pending=pendingNull?std::optional<State>{}:std::optional<State>{b};
                        serverAt=adjusted;monoAt=clock.elapsed();expiry=expires;etag=newTag;valid=true;
                    }
                }
            }
        }
        if(valid){if(!good)LOG_INFO("NG weather sync authorized for matching game session");good=true;received=true;}
        else if(enabled){
            markFailure();
            if(automatic&&(status==404||status==409||status==410)){clearSnapshot();nextPoll=clock.elapsed()+60000;}
            else if(status==401||status==403||status==404||status==410){enabled=false;LOG_INFO("NG weather sync ticket expired or revoked; weather authority unavailable");}
        }
        if(status==429){bool ok=false;int wait=r->rawHeader("Retry-After").toInt(&ok);if(ok)nextPoll=clock.elapsed()+1000LL*std::clamp(wait,16,120);}
        body.clear();r->deleteLater();
    }
public:
    NgWeatherClient(QString gameHost,int gamePort):expectedHost(std::move(gameHost)),expectedPort(gamePort){
        clock.start();
        url=QUrl::fromEncoded(qgetenv("RRS_NG_WEATHER_URL"),QUrl::StrictMode);
        token=qgetenv("RRS_NG_WEATHER_TOKEN");
        const auto m=QRegularExpression("^/weather/v1/session/([0-9a-f]{32})/state$").match(url.path());
        const auto k=QRegularExpression("^[0-9a-f]{64}$").match(QString::fromLatin1(token));
        const QString host=url.host().toLower();
        const bool fixture=qgetenv("RRS_NG_WEATHER_FIXTURE")=="1"&&url.scheme()=="http"&&(host=="127.0.0.1"||host=="::1"||host=="localhost");
        enabled=url.isValid()&&(url.scheme()=="https"||fixture)&&m.hasMatch()&&k.hasMatch()&&!host.isEmpty()&&url.userInfo().isEmpty()&&!url.hasQuery()&&!url.hasFragment();
        if(enabled){session=m.captured(1);LOG_INFO("NG weather sync configured; waiting for game route");}
        else {
            token.clear();url=QUrl::fromEncoded(qgetenv("RRS_NG_WEATHER_LIVE_URL"),QUrl::StrictMode);
            const auto liveHost=url.host().toLower();
            const bool local=qgetenv("RRS_NG_WEATHER_FIXTURE")=="1"&&url.scheme()=="http"&&(liveHost=="127.0.0.1"||liveHost=="::1"||liveHost=="localhost");
            automatic=url.isValid()&&(url.scheme()=="https"||local)&&!liveHost.isEmpty()&&url.userInfo().isEmpty()&&url.path()=="/"&&!url.hasQuery()&&!url.hasFragment();
            enabled=automatic;
            if(automatic)LOG_INFO("NG weather automatic discovery configured; waiting for game route");
            else url.clear();
        }
    }
    ~NgWeatherClient(){if(reply){QObject::disconnect(reply,nullptr,&manager,nullptr);reply->abort();}token.fill(0);}
    bool configured()const{return enabled;}
    bool connected()const{return good;}
    void disconnect(){enabled=false;good=false;token.fill(0);if(reply)reply->abort();LOG_INFO("NG weather synchronization disconnected locally");}
    void tick(const std::string& route){
        if(!enabled||route.empty())return;
        if(expectedRoute.isEmpty())expectedRoute=QString::fromStdString(route);
        if(expectedRoute!=QString::fromStdString(route)){if(!automatic){disconnect();return;}if(reply){reply->abort();}clearSnapshot();expectedRoute=QString::fromStdString(route);nextPoll=clock.elapsed();}
        if(received&&estimatedServer()>=expiry){if(!automatic){enabled=false;good=false;return;}clearSnapshot();nextPoll=clock.elapsed();}
        if(!reply&&clock.elapsed()>=nextPoll){
            QUrl target=url;
            if(automatic){QUrlQuery q;q.addQueryItem("page","weather_sync_live");q.addQueryItem("host",expectedHost);q.addQueryItem("port",QString::number(expectedPort));q.addQueryItem("route",expectedRoute);target.setQuery(q);}
            QNetworkRequest req(target);
            req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::ManualRedirectPolicy);
            req.setAttribute(QNetworkRequest::CacheLoadControlAttribute,QNetworkRequest::AlwaysNetwork);
            req.setAttribute(QNetworkRequest::CacheSaveControlAttribute,false);
            req.setTransferTimeout(8000);
            if(!automatic)req.setRawHeader("Authorization","Bearer "+token);
            req.setRawHeader("Accept","application/json");
            if(!etag.isEmpty())req.setRawHeader("If-None-Match",etag);
            requestAt=clock.elapsed();nextPoll=requestAt+16000;body.clear();reply=manager.get(req);
            QObject::connect(reply,&QIODevice::readyRead,&manager,[this](){
                if(!reply)return;body+=reply->readAll();
                if(body.size()>32768)reply->abort();
            });
            QObject::connect(reply,&QNetworkReply::finished,&manager,[this](){finished();});
        }
        if(received&&pending&&pending->effective<=estimatedServer()){current=pending;pending.reset();}
        if(received&&current&&current->revision>appliedRevision){
            appliedRevision=current->revision;
            LOG_INFO("NG weather sync applied revision %lld, preset %d, season %d",static_cast<long long>(appliedRevision),current->weather,current->season);
        }
    }
    const State* state() const {return enabled&&received&&current?&*current:nullptr;}
    float elapsed()const {
        return state()?std::max(0.0f,float(estimatedServer()-state()->effective)*0.001f):0.0f;
    }
};