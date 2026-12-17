#include <windows.h>
#include <shellapi.h>
#include <imm.h>
#include <wincrypt.h>
#include <atomic>
#include <thread>
#include <string>
#include <vector>
#include <algorithm>
#include <cstring>
#include <cwctype>
#include "badges.h"

#ifndef APP_VERSION
#define APP_VERSION L"0.1.0"
#endif

constexpr UINT TRAY=WM_APP+1;
constexpr wchar_t KEY[]=L"Software\\HanEngOverlayWindows";
constexpr wchar_t RUNKEY[]=L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t RUNNAME[]=L"HanEngOverlayWindows";
HINSTANCE instance;
HWND host,overlay;
HANDLE exitEvent,updateProcess;
std::atomic<bool> stop{false};
std::atomic<int> language{-1};
int logicalSize=20,offsetX=18,offsetY=24,opacity=255;
bool enabled=true,autoUpdate=true,avoidTooltips=true;
UINT taskbarCreated;
int lastAvoidCandidate=0;
ULONGLONG lastTooltipScan=0;
std::vector<RECT> cachedTooltipRects;
int shownLanguage=-1,shownSize=0,shownOpacity=0;
POINT lastPos{LONG_MIN,LONG_MIN};
std::wstring exePath, eventName;
NOTIFYICONDATAW tray{};

DWORD ReadSetting(const wchar_t* name,DWORD fallback){
    DWORD v=0,n=sizeof(v);
    return RegGetValueW(HKEY_CURRENT_USER,KEY,name,RRF_RT_REG_DWORD,nullptr,&v,&n)==ERROR_SUCCESS?v:fallback;
}
void WriteSetting(const wchar_t* name,DWORD value){
    HKEY k;
    if(RegCreateKeyExW(HKEY_CURRENT_USER,KEY,0,nullptr,0,KEY_SET_VALUE,nullptr,&k,nullptr)==ERROR_SUCCESS){
        RegSetValueExW(k,name,0,REG_DWORD,reinterpret_cast<const BYTE*>(&value),sizeof(value));RegCloseKey(k);
    }
}
bool StartupEnabled(){
    return RegGetValueW(HKEY_CURRENT_USER,RUNKEY,RUNNAME,RRF_RT_REG_SZ,nullptr,nullptr,nullptr)==ERROR_SUCCESS;
}
void ToggleStartup(){
    HKEY k;
    if(RegCreateKeyExW(HKEY_CURRENT_USER,RUNKEY,0,nullptr,0,KEY_SET_VALUE,nullptr,&k,nullptr)!=ERROR_SUCCESS){
        MessageBoxW(host,L"자동 실행 설정을 변경할 수 없습니다.",L"HanEng Overlay",MB_ICONERROR);return;
    }
    LSTATUS rc;
    if(StartupEnabled())rc=RegDeleteValueW(k,RUNNAME);
    else{
        std::wstring cmd=L"\""+exePath+L"\"";
        rc=RegSetValueExW(k,RUNNAME,0,REG_SZ,reinterpret_cast<const BYTE*>(cmd.c_str()),static_cast<DWORD>((cmd.size()+1)*sizeof(wchar_t)));
    }
    RegCloseKey(k);
    if(rc!=ERROR_SUCCESS)MessageBoxW(host,L"자동 실행 설정을 변경할 수 없습니다.",L"HanEng Overlay",MB_ICONERROR);
}
int ReadLanguage(){
    HWND fg=GetForegroundWindow();
    if(!fg||fg==host||fg==overlay)return -1;
    DWORD tid=GetWindowThreadProcessId(fg,nullptr);
    if(!tid)return -1;
    LANGID lang=LOWORD(reinterpret_cast<ULONG_PTR>(GetKeyboardLayout(tid)));
    if(PRIMARYLANGID(lang)==LANG_ENGLISH)return 0;
    if(PRIMARYLANGID(lang)!=LANG_KOREAN)return -1;
    GUITHREADINFO gui{};gui.cbSize=sizeof(gui);
    HWND focus=GetGUIThreadInfo(tid,&gui)&&gui.hwndFocus?gui.hwndFocus:fg;
    HWND ime=ImmGetDefaultIMEWnd(focus);
    if(!ime)return -1;
    DWORD_PTR conversion=0;
    // IMC_GETCONVERSIONMODE=1. Query the focused thread's default IME window.
    if(!SendMessageTimeoutW(ime,WM_IME_CONTROL,1,0,SMTO_ABORTIFHUNG|SMTO_BLOCK,30,&conversion))return -1;
    if(GetForegroundWindow()!=fg)return -1;
    return (conversion&IME_CMODE_NATIVE)?1:0;
}
void TrackLanguage(){
    while(!stop.load()){
        language.store(ReadLanguage());
        for(int i=0;i<10&&!stop.load();++i)Sleep(10);
    }
}
bool DrawBadge(int lang,int size,POINT pos){
    BITMAPINFO bi{};bi.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth=size;bi.bmiHeader.biHeight=-size;
    bi.bmiHeader.biPlanes=1;bi.bmiHeader.biBitCount=32;bi.bmiHeader.biCompression=BI_RGB;
    HDC dc=GetDC(nullptr);
    if(!dc)return false;
    HDC mem=CreateCompatibleDC(dc);
    void* bits=nullptr;
    HBITMAP bmp=mem?CreateDIBSection(dc,&bi,DIB_RGB_COLORS,&bits,nullptr,0):nullptr;
    if(!bmp||!bits){if(bmp)DeleteObject(bmp);if(mem)DeleteDC(mem);ReleaseDC(nullptr,dc);return false;}
    auto* dest=static_cast<unsigned char*>(bits);
    const auto* src=lang==1?badge_ko:badge_en;
    for(int y=0;y<size;y++)for(int x=0;x<size;x++){
        // Area average for small badges; input is premultiplied BGRA.
        int x0=x*BADGE_N/size,x1=std::max(x0+1,(x+1)*BADGE_N/size);
        int y0=y*BADGE_N/size,y1=std::max(y0+1,(y+1)*BADGE_N/size);
        for(int c=0;c<4;c++){
            unsigned sum=0,count=0;
            for(int yy=y0;yy<y1;yy++)for(int xx=x0;xx<x1;xx++){
                sum+=src[(yy*BADGE_N+xx)*4+c];count++;
            }
            dest[(y*size+x)*4+c]=static_cast<unsigned char>(sum/count);
        }
    }
    auto old=SelectObject(mem,bmp);
    SIZE dimensions{size,size};POINT origin{0,0};
    BLENDFUNCTION blend{AC_SRC_OVER,0,static_cast<BYTE>(opacity),AC_SRC_ALPHA};
    BOOL ok=UpdateLayeredWindow(overlay,dc,&pos,&dimensions,mem,&origin,0,&blend,ULW_ALPHA);
    SelectObject(mem,old);DeleteObject(bmp);DeleteDC(mem);ReleaseDC(nullptr,dc);
    return ok!=FALSE;
}
struct TooltipScanContext { std::vector<RECT>* rects; };
BOOL CALLBACK CollectTooltipWindow(HWND hwnd,LPARAM param){
    auto* context=reinterpret_cast<TooltipScanContext*>(param);
    if(!context||!context->rects||!IsWindowVisible(hwnd)||hwnd==host||hwnd==overlay)return TRUE;
    wchar_t className[128]{};
    int length=GetClassNameW(hwnd,className,static_cast<int>(std::size(className)));
    if(length<=0)return TRUE;
    std::wstring cls(className,static_cast<size_t>(length));
    std::transform(cls.begin(),cls.end(),cls.begin(),[](wchar_t c){return static_cast<wchar_t>(std::towlower(c));});
    // Standard Win32 tooltips and custom top-level windows whose class identifies them as tooltips.
    if(cls.find(L"tooltip")==std::wstring::npos&&cls.find(L"tool tip")==std::wstring::npos)return TRUE;
    RECT rect{};
    if(GetWindowRect(hwnd,&rect)&&rect.right>rect.left&&rect.bottom>rect.top)
        context->rects->push_back(rect);
    return TRUE;
}
bool BadgeOverlapsTooltip(POINT point,int size,const std::vector<RECT>& rects){
    RECT badge{point.x,point.y,point.x+size,point.y+size};
    for(const RECT& tip:rects){
        if(badge.left<tip.right&&badge.right>tip.left&&badge.top<tip.bottom&&badge.bottom>tip.top)
            return true;
    }
    return false;
}
void ScanTooltipWindows(){
    const ULONGLONG now=GetTickCount64();
    // The cursor overlay is refreshed every 8 ms; enumerate desktop windows at 40 ms intervals.
    if(now-lastTooltipScan<40)return;
    lastTooltipScan=now;
    cachedTooltipRects.clear();
    TooltipScanContext context{&cachedTooltipRects};
    EnumWindows(CollectTooltipWindow,reinterpret_cast<LPARAM>(&context));
}
void Follow(){
    CURSORINFO ci{};ci.cbSize=sizeof(ci);
    int lang=language.load();
    if(!enabled||lang<0||!GetCursorInfo(&ci)||!(ci.flags&CURSOR_SHOWING)){
        if(IsWindowVisible(overlay))ShowWindow(overlay,SW_HIDE);
        return;
    }
    UINT dpi=GetDpiForWindow(overlay);if(!dpi)dpi=96;
    int size=std::clamp(MulDiv(logicalSize,dpi,96),12,96);
    POINT p=ci.ptScreenPos;
    HMONITOR monitor=MonitorFromPoint(p,MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};mi.cbSize=sizeof(mi);
    int dx=MulDiv(offsetX,dpi,96),dy=MulDiv(offsetY,dpi,96);
    int gap=std::max(6,MulDiv(8,dpi,96));
    RECT bounds{};
    if(GetMonitorInfoW(monitor,&mi))bounds=mi.rcMonitor;
    else{bounds.left=0;bounds.top=0;bounds.right=GetSystemMetrics(SM_CXSCREEN);bounds.bottom=GetSystemMetrics(SM_CYSCREEN);}
    // Candidate 0 is the user's selected close/default/far position. Remaining positions
    // move around the cursor while preserving the same cursor-relative spacing.
    POINT candidates[8]={
        {p.x+dx,p.y+dy},
        {p.x-dx-size,p.y+dy},
        {p.x+dx,p.y-dy-size},
        {p.x-dx-size,p.y-dy-size},
        {p.x+dx,p.y+dy+size+gap},
        {p.x-dx-size,p.y+dy+size+gap},
        {p.x+dx+size+gap,p.y+dy},
        {p.x-dx-size-gap,p.y+dy}
    };
    for(POINT& candidate:candidates){
        candidate.x=std::clamp(candidate.x,bounds.left,bounds.right-size);
        candidate.y=std::clamp(candidate.y,bounds.top,bounds.bottom-size);
    }
    int chosen=0;
    if(avoidTooltips){
        ScanTooltipWindows();
        if(!cachedTooltipRects.empty()){
            if(BadgeOverlapsTooltip(candidates[0],size,cachedTooltipRects)){
                chosen=-1;
                // Keep the previous escape position if it is still clear to prevent jitter.
                if(lastAvoidCandidate>0&&lastAvoidCandidate<8&&
                   !BadgeOverlapsTooltip(candidates[lastAvoidCandidate],size,cachedTooltipRects))
                    chosen=lastAvoidCandidate;
                if(chosen<0){
                    for(int i=1;i<8;i++){
                        if(!BadgeOverlapsTooltip(candidates[i],size,cachedTooltipRects)){chosen=i;break;}
                    }
                }
            }
        }
    }
    if(chosen<0){
        if(IsWindowVisible(overlay))ShowWindow(overlay,SW_HIDE);
        lastAvoidCandidate=0;
        return;
    }
    lastAvoidCandidate=chosen;
    POINT dst=candidates[chosen];
    if(lang!=shownLanguage||size!=shownSize||opacity!=shownOpacity){
        if(!DrawBadge(lang,size,dst)){ShowWindow(overlay,SW_HIDE);return;}
        shownLanguage=lang;shownSize=size;shownOpacity=opacity;
        lastPos=dst;
    }else if(dst.x!=lastPos.x||dst.y!=lastPos.y){
        SetWindowPos(overlay,HWND_TOPMOST,dst.x,dst.y,0,0,SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER);
        lastPos=dst;
    }
    if(!IsWindowVisible(overlay))ShowWindow(overlay,SW_SHOWNOACTIVATE);
}
std::wstring QuotePS(const std::wstring& s){
    std::wstring out=L"'";for(auto c:s){out+=c;if(c==L'\'')out+=c;}return out+L"'";
}
void CheckUpdate(bool manual){
    if(updateProcess){
        if(WaitForSingleObject(updateProcess,0)==WAIT_TIMEOUT){
            if(manual)MessageBoxW(host,L"업데이트 확인이 이미 실행 중입니다.",L"HanEng Overlay",MB_OK);
            return;
        }
        CloseHandle(updateProcess);updateProcess=nullptr;
    }
    // Embedded updater; only the OS-provided PowerShell and HTTPS GitHub release are used.
    std::wstring script=L"$exe="+QuotePS(exePath)+L"\n$event="+QuotePS(eventName)+L"\n$current="+QuotePS(APP_VERSION)+L"\n$parent="+std::to_wstring(GetCurrentProcessId())+L"\n$manual="+(manual?L"$true":L"$false")+L"\n";
    script+=LR"PS(
$ErrorActionPreference='Stop'
Add-Type -AssemblyName System.Windows.Forms
function Say($s){[void][Windows.Forms.MessageBox]::Show($s,'HanEng Overlay')}
$stage=$null; $backup=$null; $moved=$false
try {
    [Net.ServicePointManager]::SecurityProtocol=[Net.SecurityProtocolType]::Tls12
    $root='https://github.com/SoonCheol/HanEng-Overlay-Windows/releases'
    $m=Invoke-RestMethod -Uri "$root/latest/download/update.json" -TimeoutSec 20
    if($m.version -notmatch '^0\.1\.[0-9]{1,8}$' -or $m.sha256 -notmatch '^[0-9a-fA-F]{64}$'){throw 'Invalid update manifest'}
    if([version]$m.version -le [version]$current){if($manual){Say '현재 최신 버전입니다.'};return}
    $choice=[Windows.Forms.MessageBox]::Show("새 버전 $($m.version)을 설치하시겠습니까?",'HanEng Overlay',[Windows.Forms.MessageBoxButtons]::YesNo,[Windows.Forms.MessageBoxIcon]::Information)
    if($choice -ne [Windows.Forms.DialogResult]::Yes){return}
    $dir=[IO.Path]::GetDirectoryName($exe)
    $id=[guid]::NewGuid().ToString('N')
    $stage=Join-Path $dir ("HanEngOverlay.update.$id.exe")
    $backup=Join-Path $dir ("HanEngOverlay.backup.$id.exe")
    Invoke-WebRequest -UseBasicParsing -Uri "$root/download/v$($m.version)/HanEngOverlay.exe" -OutFile $stage -TimeoutSec 90
    if((Get-FileHash -LiteralPath $stage -Algorithm SHA256).Hash -ne $m.sha256){throw 'SHA-256 mismatch'}
    $p=Get-Process -Id $parent -ErrorAction Stop
    $ev=[Threading.EventWaitHandle]::OpenExisting($event)
    try {[void]$ev.Set()}finally{$ev.Dispose()}
    if(-not $p.WaitForExit(15000)){throw 'Application did not exit'}
    Move-Item -LiteralPath $exe -Destination $backup
    $moved=$true
    Move-Item -LiteralPath $stage -Destination $exe
    $new=Start-Process -FilePath $exe -ArgumentList '--updated' -PassThru
    Start-Sleep -Seconds 2
    $new.Refresh()
    if($new.HasExited){throw 'Updated application exited unexpectedly'}
    $moved=$false
    Remove-Item -LiteralPath $backup -Force -ErrorAction SilentlyContinue
} catch {
    if($moved -and (Test-Path -LiteralPath $backup)){
        try {if(Test-Path -LiteralPath $exe){Remove-Item -LiteralPath $exe -Force};Move-Item -LiteralPath $backup -Destination $exe;Start-Process -FilePath $exe -ArgumentList '--updated'}catch{Say "복구 실패. 백업: $backup"}
    }
    if($manual -or $stage){Say "업데이트 실패: $($_.Exception.Message)"}
} finally {
    if($stage -and (Test-Path -LiteralPath $stage)){Remove-Item -LiteralPath $stage -Force -ErrorAction SilentlyContinue}
}
)PS";
    DWORD chars=0;const BYTE* raw=reinterpret_cast<const BYTE*>(script.data());
    DWORD bytes=static_cast<DWORD>(script.size()*sizeof(wchar_t));
    if(!CryptBinaryToStringW(raw,bytes,CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF,nullptr,&chars))return;
    std::wstring b64(chars,L'\0');
    if(!CryptBinaryToStringW(raw,bytes,CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF,b64.data(),&chars))return;
    b64.resize(wcslen(b64.c_str()));
    wchar_t sys[MAX_PATH];
    UINT n=GetSystemDirectoryW(sys,MAX_PATH);if(!n||n>=MAX_PATH)return;
    std::wstring ps=std::wstring(sys)+L"\\WindowsPowerShell\\v1.0\\powershell.exe";
    std::wstring cmd=L"\""+ps+L"\" -NoLogo -NoProfile -NonInteractive -WindowStyle Hidden -EncodedCommand "+b64;
    STARTUPINFOW si{};si.cb=sizeof(si);PROCESS_INFORMATION pi{};
    if(CreateProcessW(ps.c_str(),cmd.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&si,&pi)){
        CloseHandle(pi.hThread);updateProcess=pi.hProcess;
    }else if(manual)MessageBoxW(host,L"업데이트 프로세스를 시작할 수 없습니다.",L"HanEng Overlay",MB_ICONERROR);
}
void AddTray(){
    tray={};tray.cbSize=sizeof(tray);tray.hWnd=host;tray.uID=1;
    tray.uFlags=NIF_MESSAGE|NIF_ICON|NIF_TIP;tray.uCallbackMessage=TRAY;
    tray.hIcon=LoadIconW(instance,MAKEINTRESOURCEW(1));
    if(!tray.hIcon)tray.hIcon=LoadIconW(nullptr,IDI_APPLICATION);
    wcscpy_s(tray.szTip,L"HanEng Overlay " APP_VERSION);
    Shell_NotifyIconW(NIM_ADD,&tray);
}
void Menu(){
    HMENU m=CreatePopupMenu(),sz=CreatePopupMenu(),op=CreatePopupMenu(),pos=CreatePopupMenu();
    AppendMenuW(m,MF_STRING|MF_GRAYED,0,L"HanEng Overlay " APP_VERSION);
    AppendMenuW(m,MF_SEPARATOR,0,nullptr);
    AppendMenuW(m,MF_STRING|(enabled?MF_CHECKED:0),1,L"커서 아이콘 표시");
    const int sizes[]={16,20,24,28,32,40};
    for(int i=0;i<6;i++){auto s=std::to_wstring(sizes[i])+L" px";AppendMenuW(sz,MF_STRING|(logicalSize==sizes[i]?MF_CHECKED:0),100+i,s.c_str());}
    AppendMenuW(m,MF_POPUP,reinterpret_cast<UINT_PTR>(sz),L"아이콘 크기");
    const int alphas[]={255,204,153};
    for(int i=0;i<3;i++){auto s=std::to_wstring(100-i*20)+L"%";AppendMenuW(op,MF_STRING|(opacity==alphas[i]?MF_CHECKED:0),200+i,s.c_str());}
    AppendMenuW(m,MF_POPUP,reinterpret_cast<UINT_PTR>(op),L"불투명도");
    AppendMenuW(pos,MF_STRING|(offsetX==12?MF_CHECKED:0),301,L"가깝게");
    AppendMenuW(pos,MF_STRING|(offsetX==18?MF_CHECKED:0),302,L"기본");
    AppendMenuW(pos,MF_STRING|(offsetX==28?MF_CHECKED:0),303,L"멀게");
    AppendMenuW(m,MF_POPUP,reinterpret_cast<UINT_PTR>(pos),L"아이콘 위치");
    AppendMenuW(m,MF_SEPARATOR,0,nullptr);
    AppendMenuW(m,MF_STRING|(StartupEnabled()?MF_CHECKED:0),2,L"Windows 시작 시 실행");
    AppendMenuW(m,MF_STRING|(autoUpdate?MF_CHECKED:0),3,L"자동 업데이트 확인");
    AppendMenuW(m,MF_STRING|(avoidTooltips?MF_CHECKED:0),6,L"툴팁 자동 회피");
    AppendMenuW(m,MF_STRING,4,L"업데이트 확인");
    AppendMenuW(m,MF_STRING,5,L"종료");
    POINT p{};GetCursorPos(&p);SetForegroundWindow(host);
    UINT cmd=TrackPopupMenu(m,TPM_RETURNCMD|TPM_RIGHTBUTTON|TPM_NONOTIFY,p.x,p.y,0,host,nullptr);
    PostMessageW(host,WM_NULL,0,0);DestroyMenu(m);
    if(cmd==1){enabled=!enabled;WriteSetting(L"Enabled",enabled);}
    else if(cmd==2)ToggleStartup();
    else if(cmd==3){autoUpdate=!autoUpdate;WriteSetting(L"AutoUpdate",autoUpdate);if(autoUpdate)CheckUpdate(false);}
    else if(cmd==6){avoidTooltips=!avoidTooltips;WriteSetting(L"AvoidTooltips",avoidTooltips);lastAvoidCandidate=0;lastTooltipScan=0;if(!avoidTooltips)cachedTooltipRects.clear();}
    else if(cmd==4)CheckUpdate(true);
    else if(cmd==5)PostMessageW(host,WM_CLOSE,0,0);
    else if(cmd>=100&&cmd<106){logicalSize=sizes[cmd-100];WriteSetting(L"Size",logicalSize);}
    else if(cmd>=200&&cmd<203){opacity=alphas[cmd-200];WriteSetting(L"Opacity",opacity);}
    else if(cmd>=301&&cmd<=303){
        const int xs[]={12,18,28},ys[]={18,24,34};
        offsetX=xs[cmd-301];offsetY=ys[cmd-301];WriteSetting(L"OffsetX",offsetX);WriteSetting(L"OffsetY",offsetY);
    }
}
LRESULT CALLBACK HostProc(HWND h,UINT msg,WPARAM w,LPARAM l){
    if(msg==taskbarCreated){AddTray();return 0;}
    if(msg==TRAY){if(l==WM_RBUTTONUP||l==WM_LBUTTONUP||l==WM_CONTEXTMENU)Menu();return 0;}
    if(msg==WM_CLOSE){DestroyWindow(h);return 0;}
    if(msg==WM_DESTROY){Shell_NotifyIconW(NIM_DELETE,&tray);PostQuitMessage(0);return 0;}
    return DefWindowProcW(h,msg,w,l);
}
LRESULT CALLBACK OverlayProc(HWND h,UINT msg,WPARAM w,LPARAM l){
    if(msg==WM_NCHITTEST)return HTTRANSPARENT;
    if(msg==WM_MOUSEACTIVATE)return MA_NOACTIVATE;
    return DefWindowProcW(h,msg,w,l);
}
int WINAPI wWinMain(HINSTANCE inst,HINSTANCE,PWSTR args,int){
    instance=inst;
    HANDLE mutex=CreateMutexW(nullptr,TRUE,L"Local\\HanEngOverlayWindows");
    if(!mutex)return 1;
    if(GetLastError()==ERROR_ALREADY_EXISTS){CloseHandle(mutex);return 0;}
    wchar_t path[32768];DWORD n=GetModuleFileNameW(nullptr,path,32768);
    if(!n||n>=32768){CloseHandle(mutex);return 1;}
    exePath.assign(path,n);
    eventName=L"Local\\HanEngOverlayUpdateExit_"+std::to_wstring(GetCurrentProcessId());
    exitEvent=CreateEventW(nullptr,TRUE,FALSE,eventName.c_str());
    if(!exitEvent){CloseHandle(mutex);return 1;}
    logicalSize=static_cast<int>(std::clamp(ReadSetting(L"Size",20),16UL,40UL));
    offsetX=static_cast<int>(std::clamp(ReadSetting(L"OffsetX",18),12UL,28UL));
    offsetY=static_cast<int>(std::clamp(ReadSetting(L"OffsetY",24),18UL,34UL));
    opacity=static_cast<int>(std::clamp(ReadSetting(L"Opacity",255),153UL,255UL));
    enabled=ReadSetting(L"Enabled",1)!=0;autoUpdate=ReadSetting(L"AutoUpdate",1)!=0;avoidTooltips=ReadSetting(L"AvoidTooltips",1)!=0;
    taskbarCreated=RegisterWindowMessageW(L"TaskbarCreated");
    WNDCLASSW wc{};wc.hInstance=inst;wc.lpfnWndProc=HostProc;wc.lpszClassName=L"HanEngHost";
    if(!RegisterClassW(&wc))return 1;
    wc.lpfnWndProc=OverlayProc;wc.lpszClassName=L"HanEngBadge";
    if(!RegisterClassW(&wc))return 1;
    host=CreateWindowExW(WS_EX_TOOLWINDOW,L"HanEngHost",L"HanEng Overlay",WS_POPUP,0,0,0,0,nullptr,nullptr,inst,nullptr);
    overlay=CreateWindowExW(WS_EX_LAYERED|WS_EX_TRANSPARENT|WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW|WS_EX_TOPMOST,L"HanEngBadge",L"",WS_POPUP,0,0,1,1,nullptr,nullptr,inst,nullptr);
    if(!host||!overlay)return 1;
    AddTray();
    std::thread tracker(TrackLanguage);
    if(autoUpdate&&std::wstring(args).find(L"--updated")==std::wstring::npos)CheckUpdate(false);
    HANDLE timer=CreateWaitableTimerExW(nullptr,nullptr,0x00000002,TIMER_ALL_ACCESS);
    if(!timer)timer=CreateWaitableTimerW(nullptr,FALSE,nullptr);
    LARGE_INTEGER due{};due.QuadPart=-80000;
    bool periodic=timer&&SetWaitableTimer(timer,&due,8,nullptr,nullptr,FALSE);
    HANDLE handles[]={exitEvent,timer};
    bool running=true;
    while(running){
        DWORD result=MsgWaitForMultipleObjectsEx(periodic?2:1,handles,periodic?INFINITE:10,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
        if(result==WAIT_OBJECT_0)break;
        if(result==WAIT_FAILED)break;
        MSG msg;
        while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){
            if(msg.message==WM_QUIT){running=false;break;}
            TranslateMessage(&msg);DispatchMessageW(&msg);
        }
        if(running)Follow();
    }
    stop.store(true);tracker.join();
    if(IsWindow(host))DestroyWindow(host);
    if(IsWindow(overlay))DestroyWindow(overlay);
    if(timer){CancelWaitableTimer(timer);CloseHandle(timer);}
    if(updateProcess)CloseHandle(updateProcess);
    CloseHandle(exitEvent);ReleaseMutex(mutex);CloseHandle(mutex);
    return 0;
}
