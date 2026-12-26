#define UNICODE 1
#define _UNICODE 1
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <tlhelp32.h>
#include <string>
#include <vector>
#include <algorithm>
#include <cwctype>
static DWORD childPid=0;
static std::wstring ownPath(){std::wstring s(32768,L'\0');DWORD n=GetModuleFileNameW(nullptr,s.data(),(DWORD)s.size());if(!n||n>=s.size())return {};s.resize(n);return s;}
static std::wstring parent(const std::wstring& s){auto n=s.find_last_of(L"\\/");return n==std::wstring::npos?L"":s.substr(0,n);}
static std::wstring lower(std::wstring v){for(auto&c:v)c=(wchar_t)towlower(c);return v;}
static bool startsWithPath(const std::wstring& v,const std::wstring& root){auto a=lower(v),b=lower(root);if(!b.empty()&&b.back()!=L'\\')b+=L'\\';return a.size()>=b.size()&&a.compare(0,b.size(),b)==0;}
static std::wstring quote(const std::wstring& s){std::wstring r=L"\"";size_t bs=0;for(wchar_t c:s){if(c==L'\\'){++bs;continue;}if(c==L'"'){r.append(2*bs+1,L'\\');r+=c;}else{r.append(bs,L'\\');r+=c;}bs=0;}r.append(2*bs,L'\\');r+=L'"';return r;}
static bool has(const std::vector<std::wstring>& a,const std::wstring& opt){for(const auto&v:a)if(v==opt||v.rfind(opt+L"=",0)==0)return true;return false;}
static void addDefault(std::vector<std::wstring>& a,const std::wstring& opt,const std::wstring& value){if(!has(a,opt)){a.push_back(opt);a.push_back(value);}}
static int fail(const wchar_t* message,DWORD err=0){std::wstring s=message;if(err)s+=L"\nКод Windows: "+std::to_wstring(err);MessageBoxW(nullptr,s.c_str(),L"RRS NG Mod",MB_OK|MB_ICONERROR);return 1;}
static bool validHandle(HANDLE h){return h&&h!=INVALID_HANDLE_VALUE;}
static int checkRunning(const std::wstring& root){
    HANDLE h=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);if(h==INVALID_HANDLE_VALUE)return 2;
    PROCESSENTRY32W e{};e.dwSize=sizeof(e);if(!Process32FirstW(h,&e)){CloseHandle(h);return 2;}
    do{if(e.th32ProcessID==GetCurrentProcessId())continue;auto n=lower(e.szExeFile);if(n!=L"viewer.exe"&&n!=L"simulator.exe"&&n!=L"launcher.exe"&&n!=L"route-map.exe"&&n!=L"rrsnglauncher.exe")continue;
        HANDLE p=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,e.th32ProcessID);if(!p){if(GetLastError()==ERROR_INVALID_PARAMETER)continue;CloseHandle(h);return 2;}
        std::wstring path(32768,L'\0');DWORD size=(DWORD)path.size();BOOL ok=QueryFullProcessImageNameW(p,0,path.data(),&size);CloseHandle(p);if(!ok){CloseHandle(h);return 2;}path.resize(size);if(startsWithPath(path,root)){CloseHandle(h);return 1;}
    }while(Process32NextW(h,&e));CloseHandle(h);return 0;
}
static BOOL CALLBACK forwardClose(HWND hwnd,LPARAM){DWORD p=0;GetWindowThreadProcessId(hwnd,&p);if(p==childPid)PostMessageW(hwnd,WM_CLOSE,0,0);return TRUE;}
static LRESULT CALLBACK proxyWnd(HWND hwnd,UINT m,WPARAM w,LPARAM l){if(m==WM_CLOSE){if(childPid)EnumWindows(forwardClose,0);return 0;}if(m==WM_QUERYENDSESSION){if(childPid)EnumWindows(forwardClose,0);return TRUE;}return DefWindowProcW(hwnd,m,w,l);}
int WINAPI wWinMain(HINSTANCE inst,HINSTANCE,LPWSTR,int){
    int argc=0;LPWSTR* argv=CommandLineToArgvW(GetCommandLineW(),&argc);if(!argv)return fail(L"Не удалось прочитать параметры запуска.",GetLastError());
    if(argc==3&&std::wstring(argv[1])==L"--rrs-ng-mod-check-running"){auto root=std::wstring(argv[2]);LocalFree(argv);return checkRunning(root);}
    std::vector<std::wstring> args;for(int i=1;i<argc;++i)args.emplace_back(argv[i]);LocalFree(argv);
    auto own=ownPath(),bin=parent(own),root=parent(bin);if(root.empty())return fail(L"Не удалось определить папку RRS.");
    auto exe=root+L"\\rrs-ng-mod\\bin\\viewer.exe";if(GetFileAttributesW(exe.c_str())==INVALID_FILE_ATTRIBUTES)return fail(L"Файл RRS NG Mod не найден. Переустановите мод или удалите его через программы Windows.");
    addDefault(args,L"--ng-atmosphere",L"1");addDefault(args,L"--ng-stable-details",L"1");addDefault(args,L"--ng-online-weather",L"0");
    std::wstring cmd=quote(exe);for(const auto& a:args){cmd+=L' ';cmd+=quote(a);}
    HANDLE job=CreateJobObjectW(nullptr,nullptr);if(!job)return fail(L"Не удалось подготовить безопасное завершение Viewer.",GetLastError());
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION lim{};lim.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if(!SetInformationJobObject(job,JobObjectExtendedLimitInformation,&lim,sizeof(lim))){auto e=GetLastError();CloseHandle(job);return fail(L"Не удалось настроить процесс Viewer.",e);}
    WNDCLASSW wc{};wc.lpfnWndProc=proxyWnd;wc.hInstance=inst;wc.lpszClassName=L"RRSNGModViewerProxy";RegisterClassW(&wc);
    HWND win=CreateWindowExW(0,wc.lpszClassName,L"RRS NG Mod Viewer Proxy",WS_OVERLAPPED,0,0,0,0,nullptr,nullptr,inst,nullptr);
    if(!win){auto e=GetLastError();CloseHandle(job);return fail(L"Не удалось подготовить управление остановкой Viewer.",e);}
    STARTUPINFOW si{};si.cb=sizeof(si);si.hStdInput=GetStdHandle(STD_INPUT_HANDLE);si.hStdOutput=GetStdHandle(STD_OUTPUT_HANDLE);si.hStdError=GetStdHandle(STD_ERROR_HANDLE);
    BOOL inherit=validHandle(si.hStdInput)&&validHandle(si.hStdOutput)&&validHandle(si.hStdError);if(inherit)si.dwFlags|=STARTF_USESTDHANDLES;
    PROCESS_INFORMATION pi{};if(!CreateProcessW(exe.c_str(),cmd.data(),nullptr,nullptr,inherit,CREATE_SUSPENDED|CREATE_UNICODE_ENVIRONMENT,nullptr,bin.c_str(),&si,&pi)){auto e=GetLastError();DestroyWindow(win);CloseHandle(job);return fail(L"Не удалось запустить Viewer RRS NG.",e);}
    if(!AssignProcessToJobObject(job,pi.hProcess)){auto e=GetLastError();TerminateProcess(pi.hProcess,1);WaitForSingleObject(pi.hProcess,5000);CloseHandle(pi.hThread);CloseHandle(pi.hProcess);DestroyWindow(win);CloseHandle(job);return fail(L"Не удалось безопасно связать Viewer со штатным лаунчером.",e);}
    childPid=pi.dwProcessId;ResumeThread(pi.hThread);CloseHandle(pi.hThread);DWORD code=1;bool done=false;
    while(!done){DWORD r=MsgWaitForMultipleObjects(1,&pi.hProcess,FALSE,INFINITE,QS_ALLINPUT);if(r==WAIT_OBJECT_0){GetExitCodeProcess(pi.hProcess,&code);done=true;}else if(r==WAIT_OBJECT_0+1){MSG m;while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)){if(m.message==WM_QUIT){EnumWindows(forwardClose,0);continue;}TranslateMessage(&m);DispatchMessageW(&m);}}else{TerminateProcess(pi.hProcess,1);WaitForSingleObject(pi.hProcess,5000);done=true;}}
    childPid=0;CloseHandle(pi.hProcess);DestroyWindow(win);CloseHandle(job);return (int)code;
}
