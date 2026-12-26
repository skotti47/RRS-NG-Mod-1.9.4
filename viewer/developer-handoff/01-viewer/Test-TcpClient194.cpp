
#include <QCoreApplication>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QDebug>
#include <QDataStream>
#include <QtEndian>
#include "tcp-client.h"
int main(int argc,char**argv){
 QCoreApplication app(argc,argv);
 QTcpServer server; if(!server.listen(QHostAddress::LocalHost,0))return 2;
 TcpClient client; tcp_config_t cfg;cfg.host_addr="127.0.0.1";cfg.port=server.serverPort();cfg.reconnect_interval=60;
 int session=0,received=0,bad=0,requests=0,commands=0,fail=0;
 auto packet=[&](QByteArray data){network_data_t p;p.stype=STYPE_ROUTE_INFO;p.data=data;return p.serialize();};
 QByteArray big(8000,'A');QByteArray little("fresh");
 QObject::connect(&client,&TcpClient::connected,[&](){
   client.setCommandsEnabled(false);
   client.sendVehicleControl(QByteArray("must not be sent"));
   client.sendRequest(STYPE_REQUEST_ROUTE_INFO);
 });
 QObject::connect(&client,&TcpClient::sendLogMessage,[&](QString msg){
   qInfo().noquote()<<msg;if(msg.contains("invalid packet framing"))++bad;
 });
 QObject::connect(&client,&TcpClient::setRouteInfo,[&](QByteArray& data){
  ++received;
  if((received==1 && data!=big)||(received==2 && data!=little)||(received==3 && data!=big)||received>3){++fail;app.exit(3);}
  qInfo()<<"valid frame"<<received<<data.size();
  if(received==3){
    client.stopReconnect();
    QTimer::singleShot(500,&app,[&](){
     qInfo()<<"sessions"<<session<<"valid"<<received<<"invalid"<<bad<<"requests"<<requests<<"commands"<<commands<<"fail"<<fail;
     app.exit(session==4&&received==3&&bad==2&&requests>=3&&commands==0&&fail==0?0:4);
    });
  }
 });
 QObject::connect(&server,&QTcpServer::newConnection,[&](){
   auto*s=server.nextPendingConnection();
   int n=++session; qInfo()<<"loopback connection"<<n;
   QObject::connect(s,&QTcpSocket::readyRead,[&,s](){
    QByteArray bytes=s->readAll();if(bytes.size()>=6){
      if(static_cast<unsigned char>(bytes[4])==STYPE_REQUEST_ROUTE_INFO)++requests;
      else if(static_cast<unsigned char>(bytes[4])==STYPE_COMMAND_VEHICLE_CONTROL)++commands;
    }
   });
   if(n==1){
     auto p=packet(big);s->write(p.left(4));s->flush();
     QTimer::singleShot(50,s,[&,s,p](){
      s->write(p.mid(4));s->write(p.left(13));s->flush();
      QTimer::singleShot(50,s,[s](){s->disconnectFromHost();});
     });
   }else if(n==2){
    QTimer::singleShot(40,s,[s](){s->write(QByteArray(10,'\0'));s->flush();});
   }else if(n==3){
    QTimer::singleShot(40,s,[&,s](){auto p=packet(big);qToBigEndian<quint32>(7999,reinterpret_cast<uchar*>(p.data()+6));s->write(p);s->flush();});
   }else if(n==4){
    QTimer::singleShot(40,s,[&,s](){s->write(packet(little)+packet(big));s->flush();});
   }else{++fail;app.exit(5);}
 });
 QTimer::singleShot(12000,&app,[&](){qWarning()<<"timeout"<<session<<received<<bad;app.exit(6);});
 client.init(cfg); return app.exec();
}

