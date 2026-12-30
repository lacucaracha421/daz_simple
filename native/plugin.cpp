#include "dzapp.h"
#include "dzversion.h"
#include "dzskeleton.h"
#include "dzbone.h"
#include "dzplugin.h"
#include "dzmainwindow.h"
#include "dzviewportmgr.h"
#include "dzviewport.h"
#include "dz3dviewport.h"
#include "dzcamera.h"
#include "dzpanemgr.h"
#include "dzscene.h"
#include "dznode.h"
#include "dzcontentmgr.h"
#include "dzfloatproperty.h"
#include "dzundostack.h"
#include "dzerrorcodes.h"
#include "dzquat.h"
#include "dzvec3.h"
#include <QTimer>
#include <QPointer>
#include <QFile>
#include <QSaveFile>
#include <QDateTime>
#include <QDir>
#include <deque>
#include <sstream>
#include <cmath>
#define TASHA_HOSTED_IN_DAZ
#include "../ui/panel.h"
#include "panel_status.h"

namespace {
const QString root = QStringLiteral("V:/tools/daz-quick/");
using Pose = std::array<int,12>;
const std::map<std::string,Pose> presets = {
    {"rest",{}}, {"relax",{-8,2,6,0,5,3,12,8,0,5,0,7}},
    {"hello",{-9,3,5,0,4,70,10,88,3,0,4,0}},
    {"look",{32,-4,12,3,6,4,15,22,0,8,0,11}}
};
void logEvent(QString text){ dzApp->writeToLog("TashaSDK: "+text, true); }
bool valid(const Pose &pose) {
    for(int i=0;i<12;++i) {
        auto &def=PosePanelImpl::kDefs[i];
        if(pose[i]<def.lo || pose[i]>def.hi) return false;
    }
    return true;
}
QByteArray encode(const Pose &p){
    QByteArray line;
    for(int i=0;i<12;++i){if(i)line+=' ';line+=QByteArray::number(p[i]);}
    return line+'\n';
}
bool saveFile(QString path,const QByteArray &bytes) {
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes)==bytes.size() && file.commit();
}
struct Rig {
    struct Channel {
        int index;
        QPointer<DzFloatProperty> property;
        float scale, offset;
    };
    QPointer<DzSkeleton> actor;
    std::vector<Channel> channels;
    QPointer<DzFloatProperty> arms[2][3];
    bool bind(DzSkeleton* skeleton) {
        actor=skeleton;
        if(!actor) return false;
        auto prop=[&](QString name, char axis)->DzFloatProperty*{
            auto bone=actor->findBone(name);
            if(!bone) return nullptr;
            return axis=='X' ? bone->getXRotControl() : axis=='Y' ? bone->getYRotControl() : bone->getZRotControl();
        };
        auto add=[&](int i,QString name,char axis,float k,float b=0) {
            channels.push_back({i,prop(name,axis),k,b});
        };
        add(0,"head",'Y',.7f);add(0,"neck1",'Y',.3f);
        add(1,"head",'X',.7f);add(1,"neck2",'X',.3f);
        for(int i=1;i<=4;++i) {
            auto name=QString("spine%1").arg(i);
            add(2,name,'Y',.25f);add(3,name,'X',.25f);
        }
        for(int s=0;s<2;++s) {
            auto side=QString(s?"r_":"l_"); float sign=s?-1.f:1.f;
            add(4+s,side+"upperarm",'Z',sign*.89f,-sign*33);
            add(4+s,side+"shoulder",'Z',sign*.11f);
            add(8+s,side+"thigh",'X',-1);add(10+s,side+"shin",'X',1);
            for(int j=0;j<3;++j)arms[s][j]=prop(side+"forearm","XYZ"[j]);
        }
        return alive();
    }
    bool alive() const {
        if(!actor || dzScene->findNode("Tasha")!=actor.data()) return false;
        for(auto &c:channels) if(!c.property) return false;
        for(auto &a:arms) for(auto &p:a) if(!p) return false;
        return true;
    }
    Pose read() const {
        Pose v{};bool done[12]={};
        for(auto &c:channels) {
            int i=c.index;
            if(done[i])continue;
            done[i]=true;
            auto &def=PosePanelImpl::kDefs[i];
            v[i]=std::clamp((int)std::lround((c.property->getValue()-c.offset)/c.scale),def.lo,def.hi);
        }
        for(int s=0;s<2;++s)
            v[6+s]=std::min(135,(int)std::lround(std::abs(arms[s][2]->getValue())+std::abs(arms[s][0]->getValue())/.75));
        return v;
    }
    void apply(const Pose &v,int index=-1) {
        for(auto &c:channels) if(index<0||index==c.index)
            c.property->setValue(c.scale*v[c.index]+c.offset);
        for(int s=0;s<2;++s) {
            if(index>=0 && index!=4+s && index!=6+s) continue;
            float sign=s?-1.f:1.f, wave=std::clamp((v[4+s]-28)/42.f,0.f,1.f);
            float bent=(float)v[6+s];
            arms[s][0]->setValue(-bent*(1-wave)*.75f);
            arms[s][1]->setValue(-sign*bent*(1-wave)*.70f);
            arms[s][2]->setValue(sign*bent*wave);
        }
    }
};
}

class TashaPlugin final : public DzPlugin {
    Rig rig;
    HWND panel=nullptr, owner=nullptr;
    QTimer *poll=nullptr;
    std::deque<Pose> history;
    ULONGLONG lastAdjust=0;
    bool compact=false, lab=false, closing=false, busy=false;
    QString standard, poseDir;
    static inline TashaPlugin *active=nullptr;
public:
    TashaPlugin():DzPlugin("Tasha Pose") {}
    void startup() override {
        DzPlugin::startup();
        const auto instance=dzApp->instanceName();
        lab=instance=="TashaPoseSDKLab";
        if(!lab && instance!="TashaPoseSDK") return;
        logEvent("startup "+instance);
        QTimer::singleShot(100,this,[this]{startWorkspace();});
    }
    void shutdown() override {
        closeWorkspace();
        DzPlugin::shutdown();
    }
private:
    void closeWorkspace() {
        if(closing) return;
        closing=true;
        if(poll)poll->stop();
        if(active==this)active=nullptr;
        if(panel && IsWindow(panel))DestroyWindow(panel);
        if(panel)UnregisterClassW(L"TashaPosePanel",GetModuleHandleW(nullptr));
        panel=nullptr;
    }
    void startWorkspace(){
        if(closing || dzApp->isClosing())return;
        auto win=dzApp->getInterface();
        if(!win || dzApp->isStarting() || dzApp->hasActiveModalWidget() || !dzScene || dzScene->isLoading()){
            QTimer::singleShot(300,this,[this]{startWorkspace();});return;
        }
        if(dzScene->getNumNodes()!=0){logEvent("startup skipped - occupied scene");return;}
        QObject::connect(win,&DzMainWindow::aboutToClose,this,[this]{closeWorkspace();});
        auto cm=dzApp->getContentMgr();
        auto library=root+"model/Library";
        if(!cm->contentDirectoryIsMapped(library))cm->addContentDirectory(library,false);
        if(!cm->openFile(library+"/Tasha.duf",true) ||
           !rig.bind(qobject_cast<DzSkeleton*>(dzScene->findNode("Tasha")))){
            logEvent("missing model or rig");return;
        }
        if(closing)return;
        poseDir=root+(lab?"test/native-poses/":"poses/");
        QDir().mkpath(poseDir);
        standard=dzApp->getAppDataInstancePath()+"/tasha-standard.dsx";
        auto pm=win->getPaneMgr();
        if(pm->getNumPaneGroups()<2)
            pm->restoreLayout(dzApp->getHomePath()+"/resources/layouts/City Limits Lite.dsx",false);
        if(pm->saveLayout(standard,"DAZ Studio")!=DZ_NO_ERROR){logEvent("layout save failed");return;}
        owner=reinterpret_cast<HWND>(win->winId());
        layout(true);
        camera(false);
        rig.apply(presets.at("relax"));
        active=this;
        panel=CreatePosePanel(owner,send);
        if(!panel){active=nullptr;layout(false);logEvent("panel creation failed");return;}
        sync();
        showStatus("ok");
        logEvent("ready "+QString::fromLatin1(encode(rig.read()).trimmed()));
        poll=new QTimer(this);
        QObject::connect(poll,&QTimer::timeout,this,[this]{
            if(closing || busy || dzApp->isClosing() || dzApp->hasActiveModalWidget() || dzScene->isLoading())return;
            if(!IsWindow(panel)){
                poll->stop();
                if(compact)layout(false);
                closeWorkspace();
                return;
            }
            sync();
        });
        poll->start(450);
    }
    void sync(){
        if(!rig.alive()){showStatus("missing");return;}
        auto pose=rig.read();PosePanelSetPose(pose.data(),(int)pose.size());
    }
    Dz3DViewport *viewport(){
        auto vp=dzApp->getInterface()->getViewportMgr()->getActiveViewport();
        auto v=vp?vp->get3DViewport():nullptr;
        if(v){
            v->setShadeStyle(Dz3DViewport::Textured);v->setFloorStyle(Dz3DViewport::NoFloor);
            v->setAspectOn(false);
        }
        return v;
    }
    std::string camera(bool face){
        auto v=viewport();
        auto c=v?v->getCamera():nullptr;
        if(!c || dzScene->findNodeIndex(c)>=0)return "camera";
        float d=face?106.f:265.f;
        c->setWSRot(DzQuat(0,0,0,1));
        c->setWSPos(DzVec3(0.f,face?148.f:86.f,d));
        c->setFocalLength(45); c->setFocalDistance(d);
        return face?"face":"frame";
    }
    std::string layout(bool simple){
        auto mgr=dzApp->getInterface()->getPaneMgr();
        if(mgr->restoreLayout(simple?root+"bridge/Studio.dsx":standard,false)!=DZ_NO_ERROR)return "error";
        compact=simple;
        if(simple){mgr->hideAllToolBars();dzScene->selectAllNodes(false);}
        viewport();
        if(panel && IsWindow(panel)){
            RECT a,b;GetWindowRect(owner,&a);GetWindowRect(panel,&b);
            int margin=MulDiv(14,GetDpiForWindow(panel),96);
            auto p=PosePanelImpl::ClampTo(PosePanelImpl::WorkArea(MonitorFromWindow(owner,MONITOR_DEFAULTTONEAREST)),
                compact?a.right-(b.right-b.left)-margin:a.left+margin,b.top,SIZE{b.right-b.left,b.bottom-b.top});
            SetWindowPos(panel,nullptr,p.x,p.y,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
        }
        return compact?"compact":"normal";
    }
    static void send(const char* text){
        if(!active || !text)return;
        QTimer::singleShot(0,active,[self=active,line=std::string(text)]{
            if(self->closing || self->busy || dzApp->isClosing() || !IsWindow(self->panel))return;
            if(dzApp->hasActiveModalWidget() || dzScene->isLoading())return;
            self->busy=true;
            auto status=self->rig.alive()?self->run(line):std::string("missing");
            if(!self->closing){
                self->sync();showStatus(status);
                if(self->lab && self->rig.alive())
                    logEvent(QString::fromStdString(status)+" "+QString::fromLatin1(encode(self->rig.read()).trimmed()));
            }
            self->busy=false;
        });
    }
    std::string run(const std::string &line) {
        std::istringstream args(line);
        std::string op;
        args>>op;
        if(op=="frame"||op=="face")return camera(op=="face");
        if(op=="toggleui")return layout(!compact);
        Pose before=rig.read(),values=before;
        if(op=="save"){
            const auto name=poseDir+"Tasha-"+QString::number(QDateTime::currentMSecsSinceEpoch())+".pose";
            auto bytes=encode(before);
            return saveFile(name,bytes)&&saveFile(poseDir+"latest.pose",bytes)?"saved":"ioerror";
        }
        int index=-1;
        if(op=="undo"){
            if(history.empty())return "empty";
            values=history.back();history.pop_back();lastAdjust=0;
        }else if(op=="load"){
            QFile file(poseDir+"latest.pose");
            if(!file.open(QIODevice::ReadOnly))return "nosave";
            std::istringstream data(file.readLine(200).toStdString());
            for(auto &n:values) if(!(data>>n))return "error";
        }else if(op=="preset"){
            args>>op;
            auto preset=presets.find(op);
            if(preset==presets.end())return "error";
            values=preset->second;
        }else if(op=="set"){
            if(!(args>>index) || index<0 || index>=12 || !(args>>values[index]))return "error";
        }else return "error";
        if(!valid(values))return "error";
        if(op!="undo" && values!=before) {
            auto now=GetTickCount64();
            if(index<0||!lastAdjust||now-lastAdjust>420){
                if(history.size()>=70)history.pop_front();
                history.push_back(before);
            }
            lastAdjust=index>=0?now:0;
        }
        if(compact&&dzScene->getPrimarySelection())dzScene->selectAllNodes(false);
        DzUndoStackHold changes;
        rig.apply(values,index);
        changes.accept("Tasha pose");
        return op;
    }
};

DZ_CUSTOM_PLUGIN_DEFINITION(TashaPlugin);
DZ_PLUGIN_AUTHOR("Tasha Pose");
DZ_PLUGIN_VERSION(1,0,0,0);
DZ_PLUGIN_DESCRIPTION(QStringLiteral("Pose controls for the dedicated TashaPoseSDK workspace."));
