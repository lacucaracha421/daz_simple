#include "ui/panel.h"
#include <filesystem>
#include <fstream>
#include <sstream>
#include <deque>
#include <map>
#include <shellapi.h>
#pragma comment(lib, "shell32.lib")
namespace fs=std::filesystem;
namespace {
fs::path folder;
DWORD pid=0;
HWND owner=nullptr, panel=nullptr;
HANDLE process=nullptr;
std::deque<std::string> queue;
std::string latest;
int sequence=0;
bool waiting=false;
ULONGLONG sent=0, refresh=0;
bool notified=false;
bool compact=true;

std::string readLine(const fs::path& p) {
    std::ifstream in(p);
    std::string s;
    if(!std::getline(in,s) || in.eof()) return {};
    return s;
}
bool publish(const char *name, const std::string& s) {
    auto tmp=folder/"pending";
    std::ofstream out(tmp,std::ios::trunc);
    out<<s<<'\n';out.close();
    if(!out)return false;
    return MoveFileExW(tmp.c_str(),(folder/name).c_str(),MOVEFILE_REPLACE_EXISTING)!=0;
}
BOOL CALLBACK findOwner(HWND h, LPARAM) {
    DWORD other=0;
    GetWindowThreadProcessId(h, &other);
    if(other!=pid || !IsWindowVisible(h))return TRUE;
    WCHAR title[300]={};GetWindowTextW(h,title,300);
    if(wcsstr(title,L"[TashaPose") && wcsstr(title,L"DAZ Studio")) { owner=h;return FALSE; }
    return TRUE;
}
void showPose(const std::string& line) {
    int values[12]={};
    std::istringstream in(line);
    for(auto& v:values)if(!(in>>v))return;
    latest=line;
    PosePanelSetPose(values,12);
}
void enqueue(const char* cmd) {
    std::string s(cmd);
    if(!queue.empty() && s.find("set ")==0 && queue.back().find(s.substr(0,s.rfind(' ')+1))==0)
        queue.back()=s;
    else queue.push_back(s);
}
void showStatus(const std::string& msg){
    static const std::map<std::string,const wchar_t*> messages={
        {"ok",L"준비 완료  ·  슬라이더를 끌어 자세 조절"},
        {"rest",L"중립 자세"},{"relax",L"편안한 자세"},{"hello",L"인사 자세"},{"look",L"옆을 보는 자세"},
        {"set",L"조절 완료  ·  두 번 클릭하면 해당 관절 초기화"},
        {"saved",L"포즈 저장 완료  ·  조절값 12개"},
        {"load",L"최근 저장한 포즈 적용"},{"undo",L"직전 포즈 복원"},
        {"frame",L"전신 보기  ·  휠로 확대 및 축소"},{"face",L"얼굴 보기  ·  휠로 확대 및 축소"},
        {"empty",L"되돌릴 포즈 없음"},{"nosave",L"저장된 포즈 없음"},{"ioerror",L"포즈 저장 실패"},
        {"camera",L"원근 보기에서만 전환 가능"},{"missing",L"타샤 모델을 다시 열어야 합니다"},
        {"normal",L"DAZ 패널 표시  ·  다시 누르면 간편 화면"},
        {"compact",L"간편 화면  ·  DAZ 패널 숨김"}
    };
    auto it=messages.find(msg);
    PosePanelStatus(it==messages.end()?L"요청을 적용하지 못했습니다":it->second);
}
void step() {
    auto now=GetTickCount64();
    if(WaitForSingleObject(process,0)!=WAIT_TIMEOUT || !IsWindow(owner)){
        DestroyWindow(panel);return;
    }
    if(waiting) {
        std::string ack=readLine(folder/"ack"),result;
        std::istringstream data(ack);int id=0;
        if(data>>id>>result && id==sequence){
            waiting=false;notified=false;
            std::string pose;std::getline(data,pose);
            showPose(pose);showStatus(result);
            if(result=="normal"||result=="compact"){
                compact=result=="compact";
                // Keep the DAZ scene tree accessible while its native panes are visible.
                RECT a,b;GetWindowRect(owner,&a);GetWindowRect(panel,&b);
                int margin=MulDiv(14,GetDpiForWindow(panel),96);
                auto p=PosePanelImpl::ClampTo(PosePanelImpl::WorkArea(MonitorFromWindow(owner,MONITOR_DEFAULTTONEAREST)),
                    compact?a.right-(b.right-b.left)-margin:a.left+margin,b.top,SIZE{b.right-b.left,b.bottom-b.top});
                SetWindowPos(panel,nullptr,p.x,p.y,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
            }
            refresh=now+360;
        }else if(now-sent>3500 && !notified){PosePanelStatus(L"DAZ 응답 대기  ·  열린 대화상자 확인");notified=true;}
    }
    if(!waiting && !queue.empty()){
        if(publish("cmd",std::to_string(sequence+1)+" "+queue.front())){
            ++sequence;waiting=true;sent=now;queue.pop_front();
        }else PosePanelStatus(L"명령 전달 실패");
    }else if(!waiting && refresh && now>refresh){showPose(latest);refresh=0;}
    static ULONGLONG nextPoll=0;
    if(!waiting && now>nextPoll){
        nextPoll=now+400;
        std::string state=readLine(folder/"state");
        std::istringstream in(state);
        int id=-1;
        if(in>>id && id==sequence){
            std::string pose;std::getline(in,pose);
            if(pose!=latest)showPose(pose);
        }
    }
}
int fail(const wchar_t* reason){
    MessageBoxW(nullptr,reason,L"타샤 포즈",MB_ICONWARNING);return 1;
}
}
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR args, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const bool test=wcscmp(args,L"--verify")==0;
    const wchar_t* instance=test?L"TashaPoseLab":L"TashaPose";
    HANDLE mutex=CreateMutexW(nullptr,FALSE,test?L"Local\\TashaPoseTest":L"Local\\TashaPosePanel");
    if(!mutex)return 1;
    if(GetLastError()==ERROR_ALREADY_EXISTS) {
        if(HWND h=FindWindowW(L"TashaPosePanel",nullptr)){
            if(HWND o=GetWindow(h,GW_OWNER)){if(IsIconic(o))ShowWindowAsync(o,SW_RESTORE);SetForegroundWindow(o);}
            ShowWindowAsync(h,SW_SHOWNORMAL);SetForegroundWindow(h);
        }
        return 0;
    }
    WCHAR exe[MAX_PATH];GetModuleFileNameW(nullptr,exe,MAX_PATH);
    fs::path root=fs::path(exe).parent_path();
    const fs::path app=L"C:\\Program Files\\DAZ 3D\\DAZStudio6\\DAZStudio.exe";
    auto script=root/"bridge"/"start.dsa";
    if(!fs::exists(script)||!fs::exists(root/"model"/"Library"/"Tasha.duf")||!fs::exists(app))
        return fail(L"DAZ Studio 6 또는 타샤 파일을 찾을 수 없습니다.");
    std::wstring session=L"t"+std::to_wstring(GetTickCount64())+std::to_wstring(GetCurrentProcessId());
    folder=root/"runtime"/session;
    std::error_code error;
    if(!fs::create_directories(folder,error))return fail(L"작업 폴더를 만들 수 없습니다.");
    std::wstring cmd=L"\""+app.wstring()+L"\" -instanceName "+instance+L" -copyAppSettings . -copySessionUI . -noDefaultScene ";
    if(test)cmd+=L"-noPrompt ";
    cmd+=L"-scriptArg "+session+L" \""+script.wstring()+L"\"";
    STARTUPINFOW si{sizeof(si)};PROCESS_INFORMATION pi{};
    if(!CreateProcessW(app.c_str(),cmd.data(),nullptr,nullptr,FALSE,0,nullptr,app.parent_path().c_str(),&si,&pi))
        return fail(L"DAZ Studio 실행 실패");
    CloseHandle(pi.hThread);pid=pi.dwProcessId;process=pi.hProcess;
    std::ofstream(folder/"pid")<<pid<<'\n';
    std::string ready;
    auto deadline=GetTickCount64()+150000;
    while(GetTickCount64()<deadline && WaitForSingleObject(process,100)==WAIT_TIMEOUT){
        ready=readLine(folder/"ready");if(ready.empty())continue;
        if(ready=="error")break;
        EnumWindows(findOwner,0);if(owner)break;
    }
    if(!owner || ready.find("ready ")!=0){
        publish("stop","stop");
        return fail(L"타샤를 불러오지 못했습니다. DAZ의 알림 창이나 로그를 확인하세요.");
    }
    panel=CreatePosePanel(owner,enqueue);
    if(!panel){publish("stop","stop");return fail(L"포즈 패널을 열 수 없습니다.");}
    showPose(ready.substr(6));showStatus("ok");
    SetTimer(panel,22,16,nullptr);
    MSG msg;
    while(GetMessageW(&msg,nullptr,0,0)>0){
        if(msg.message==WM_TIMER && msg.hwnd==panel && msg.wParam==22){step();continue;}
        TranslateMessage(&msg);DispatchMessageW(&msg);
    }
    publish("stop","stop");
    CloseHandle(process);CloseHandle(mutex);return 0;
}
