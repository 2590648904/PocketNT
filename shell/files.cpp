#include "files.hpp"

#include "programs.hpp"

#include <commctrl.h>
#include <commdlg.h>
#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>

#include <algorithm>

namespace files {

static bool one_of(const wchar_t *file, const wchar_t *types) {
    const std::wstring dot = std::wstring(PathFindExtensionW(file)) + L" ";
    return dot.size() > 2 && StrStrIW(types, dot.c_str());
}

// Each type is followed by a space.
static constexpr wchar_t kPictures[] = L".jpg .jpeg .jpe .jfif .png .gif .bmp .dib .ico .tif .tiff .wdp .jxr ",
                         kMedia[] = L".mp4 .m4v .mp4v .mov .mkv .avi .wmv .asf .mpg .mpeg .mpe .m2v .mod .vob .ts .tts .m2t .m2ts .mts .3gp .3gpp .3g2 .flv .webm .ogv "
                                    L".mp3 .mp2 .m4a .aac .adt .adts .flac .wav .wma .aif .aiff .aifc .au .snd .mid .midi .rmi .mka .ogg .oga .opus .m3u .m3u8 .wpl .zpl .xspf ",
                         kBrowserMedia[] = L".mp4 .m4v .webm .mp3 .m4a .aac .flac .wav .ogg .oga .opus .ogv ",
                         kPages[] = L".htm .html .xhtml .xht .shtml .svg .webp .avif .mht .mhtml ",
                         kText[] = L".log .ini .inf .cfg .conf .csv .tsv .json .xml .yaml .yml .toml .md .srt .vtt .sub .nfo .c .h .cpp .hpp .cs .java .py .js .css .sh .sql .properties .gitignore ";

bool picture(const wchar_t *file) { return one_of(file, kPictures); }

// Its path, if it is there and not a 32-bit program.
static std::wstring usable(const std::wstring &path) {
    wchar_t full[MAX_PATH] = L"";
    ExpandEnvironmentStringsW(path.c_str(), full, MAX_PATH);
    PathUnquoteSpacesW(full);
    HANDLE f = CreateFileW(full, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return {};
    BYTE head[2048] = {};
    DWORD got = 0;
    ReadFile(f, head, sizeof head, &got, nullptr);
    CloseHandle(f);
    const DWORD pe = *reinterpret_cast<DWORD *>(head + 0x3C);
    const WORD machine = pe < sizeof head - 6 ? *reinterpret_cast<WORD *>(head + pe + 4) : 0;
    return machine == IMAGE_FILE_MACHINE_ARM64 || machine == IMAGE_FILE_MACHINE_AMD64 ? full : L"";
}

static std::wstring installed(const wchar_t *exe, std::initializer_list<const wchar_t *> places) {
    for (HKEY root : {HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE}) {
        wchar_t path[MAX_PATH] = L"";
        DWORD size = sizeof path;
        const std::wstring key = std::wstring(L"Software\\Microsoft\\Windows\\CurrentVersion\\App Paths\\") + exe;
        if (RegGetValueW(root, key.c_str(), nullptr, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ, nullptr, path, &size) == ERROR_SUCCESS)
            if (std::wstring p = usable(path); !p.empty()) return p;
    }
    for (const wchar_t *place : places)
        if (std::wstring p = usable(std::wstring(place) + L"\\" + exe); !p.empty()) return p;
    return {};
}

static std::wstring player() {
    std::wstring p = installed(L"vlc.exe", {L"%ProgramFiles%\\VideoLAN\\VLC"});
    if (p.empty()) p = installed(L"mpc-hc64.exe", {L"%ProgramFiles%\\MPC-HC"});
    if (p.empty()) p = installed(L"mpc-be64.exe", {L"%ProgramFiles%\\MPC-BE"});
    return p;
}

static std::wstring browser() {
    std::wstring p = installed(L"chrome.exe", {L"%ProgramFiles%\\Google\\Chrome\\Application", L"%LocalAppData%\\Google\\Chrome\\Application"});
    if (p.empty()) p = installed(L"msedge.exe", {L"%ProgramFiles(x86)%\\Microsoft\\Edge\\Application", L"%ProgramFiles%\\Microsoft\\Edge\\Application"});
    if (p.empty()) p = installed(L"firefox.exe", {L"%ProgramFiles%\\Mozilla Firefox"});
    return p;
}

static std::wstring editor() {
    std::wstring p = installed(L"notepad++.exe", {L"%ProgramFiles%\\Notepad++"});
    return p.empty() ? usable(L"%SystemRoot%\\System32\\notepad.exe") : p;
}

static std::wstring self() {
    wchar_t me[MAX_PATH];
    GetModuleFileNameW(nullptr, me, MAX_PATH);
    return me;
}

static bool start(const std::wstring &program, const std::wstring &args, const wchar_t *file) {
    SHELLEXECUTEINFOW info{};
    info.cbSize = sizeof info;
    info.fMask = SEE_MASK_NOASYNC;
    info.lpFile = program.c_str();
    info.lpParameters = args.c_str();
    std::wstring folder(file);
    folder.resize(std::min(folder.rfind(L'\\') + 1, folder.size()));
    info.lpDirectory = folder.empty() ? nullptr : folder.c_str();
    info.nShow = SW_SHOWNORMAL;
    return ShellExecuteExW(&info);
}

static std::wstring quoted(const wchar_t *what) { return std::wstring(L"\"") + what + L"\""; }

int open(const wchar_t *what) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    std::wstring program, before;
    const bool address = StrStrIW(what, L"http://") == what || StrStrIW(what, L"https://") == what;
    if (address) program = browser();
    else if (one_of(what, kPictures)) program = self(), before = L"view ";
    else if (one_of(what, kMedia)) {
        program = player();
        if (program.empty() && one_of(what, kBrowserMedia)) program = browser();
    } else if (one_of(what, kPages)) program = browser();
    else if (one_of(what, L".pdf ")) {
        program = installed(L"SumatraPDF.exe", {L"%ProgramFiles%\\SumatraPDF", L"%LocalAppData%\\SumatraPDF"});
        if (program.empty()) program = browser();
    } else if (one_of(what, L".rtf ")) program = usable(L"%ProgramFiles%\\Windows NT\\Accessories\\wordpad.exe");
    else if (one_of(what, kText)) program = editor();
    // Its first window is the page, not the one that asks to sign in.
    if (!lstrcmpiW(PathFindFileNameW(program.c_str()), L"chrome.exe")) before = L"--no-first-run --no-default-browser-check ";
    const bool ok = (!program.empty() && start(program, before + quoted(what), address ? L"" : what)) || ui::to_android(L"open", what);
    CoUninitialize();
    return ok ? 0 : 1;
}

// ---- Open with ----

struct Choice {
    std::wstring name, program, before;  // no program: Android
};

static int language() {  // of what Windows has no words for
    const WORD l = PRIMARYLANGID(GetUserDefaultUILanguage());
    return l == LANG_ARABIC ? 1 : l == LANG_CHINESE ? 2 : 0;
}

static std::vector<Choice> choices(const wchar_t *file) {
    static const wchar_t *const kViewer[] = {L"PocketNT pictures", L"عارض الصور في PocketNT", L"PocketNT 图片"},
                       *const kAndroid[] = {L"An Android app", L"تطبيق أندرويد", L"Android 应用"};
    std::vector<Choice> all;
    if (picture(file)) all.push_back({kViewer[language()], self(), L"view "});
    wchar_t windows[MAX_PATH];
    const UINT n = GetWindowsDirectoryW(windows, MAX_PATH);
    std::vector<programs::Program> *found = programs::find();
    for (const programs::Program &p : *found) {
        std::wstring target = p.path;
        IShellLinkW *link = nullptr;
        IPersistFile *in = nullptr;
        if (!lstrcmpiW(PathFindExtensionW(target.c_str()), L".lnk") &&
            SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, reinterpret_cast<void **>(&link)))) {
            wchar_t path[MAX_PATH] = L"";
            if (SUCCEEDED(link->QueryInterface(IID_IPersistFile, reinterpret_cast<void **>(&in))) && SUCCEEDED(in->Load(p.path.c_str(), STGM_READ)))
                link->GetPath(path, MAX_PATH, nullptr, 0);
            target = path;
            if (in) in->Release();
            link->Release();
        }
        // Of Windows' own, only the editor opens files.
        const wchar_t *name = PathFindFileNameW(target.c_str());
        if (!StrCmpNIW(target.c_str(), windows, static_cast<int>(n)) && lstrcmpiW(name, L"notepad.exe")) continue;
        if (StrStrIW(name, L"unins") || usable(target).empty()) continue;
        if (std::none_of(all.begin(), all.end(), [&](const Choice &c) { return !lstrcmpiW(c.program.c_str(), target.c_str()); }))
            all.push_back({p.name, target, L""});
    }
    all.push_back({kAndroid[language()], L"", L""});
    return all;
}

// This user's programs for the type from now on, also instead of one that an installer registered.
static void always(const wchar_t *file, const Choice &c) {
    const wchar_t *ext = PathFindExtensionW(file);
    const std::wstring id = std::wstring(L"PocketNT") + ext, classes = L"Software\\Classes\\";
    const std::wstring command = c.program.empty() ? quoted(self().c_str()) + L" android open \"%1\"" : quoted(c.program.c_str()) + L" " + c.before + L"\"%1\"";
    auto set = [](const std::wstring &key, const std::wstring &text) {
        RegSetKeyValueW(HKEY_CURRENT_USER, key.c_str(), nullptr, REG_SZ, text.c_str(), static_cast<DWORD>((text.size() + 1) * 2));
    };
    // The type keeps its name and picture.
    wchar_t text[MAX_PATH] = L"";
    DWORD n = MAX_PATH;
    if (AssocQueryStringW(ASSOCF_NONE, ASSOCSTR_FRIENDLYDOCNAME, ext, nullptr, text, &n) == S_OK) set(classes + id, text);
    n = MAX_PATH;
    if (AssocQueryStringW(ASSOCF_NONE, ASSOCSTR_DEFAULTICON, ext, nullptr, text, &n) == S_OK) set(classes + id + L"\\DefaultIcon", text);
    set(classes + id + L"\\shell\\open\\command", command);
    set(classes + ext, id);
    SHDeleteKeyW(HKEY_CURRENT_USER, (std::wstring(L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FileExts\\") + ext + L"\\UserChoice").c_str());
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
}

static std::wstring browse(const wchar_t *types, const wchar_t *folder) {
    using Ask = BOOL(WINAPI *)(OPENFILENAMEW *);
    HMODULE dialogs = LoadLibraryW(L"comdlg32.dll");
    auto ask = dialogs ? reinterpret_cast<Ask>(reinterpret_cast<void *>(GetProcAddress(dialogs, "GetOpenFileNameW"))) : nullptr;
    wchar_t path[MAX_PATH] = L"", from[MAX_PATH] = L"";
    ExpandEnvironmentStringsW(folder, from, MAX_PATH);
    OPENFILENAMEW o{};
    o.lStructSize = sizeof o;
    o.lpstrFilter = types;
    o.lpstrFile = path;
    o.nMaxFile = MAX_PATH;
    o.lpstrInitialDir = from;
    o.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY;
    return ask && ask(&o) ? path : L"";
}

int open_with(const wchar_t *file) {
    static const wchar_t *const kAsk[] = {L"Which program opens this file?", L"بأي برنامج تريد فتح هذا الملف؟", L"用哪个程序打开此文件？"},
                       *const kAlways[] = {L"Always use it for %s files", L"استخدمه دائما لملفات %s", L"始终用于 %s 文件"},
                       *const kOther[] = {L"Another program...", L"برنامج آخر...", L"其他程序..."};
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    SetProcessDPIAware();
    // The task dialog is in the newer common controls only, which shell32's manifest asks for.
    wchar_t shell[MAX_PATH];
    GetSystemDirectoryW(shell, MAX_PATH);
    lstrcatW(shell, L"\\shell32.dll");
    ACTCTXW with{};
    with.cbSize = sizeof with;
    with.dwFlags = ACTCTX_FLAG_RESOURCE_NAME_VALID;
    with.lpSource = shell;
    with.lpResourceName = MAKEINTRESOURCEW(124);
    ULONG_PTR cookie = 0;
    HANDLE context = CreateActCtxW(&with);
    if (context != INVALID_HANDLE_VALUE) ActivateActCtx(context, &cookie);
    HMODULE controls = LoadLibraryW(L"comctl32.dll");
    using Dialog = HRESULT(WINAPI *)(const TASKDIALOGCONFIG *, int *, int *, BOOL *);
    auto dialog = controls ? reinterpret_cast<Dialog>(reinterpret_cast<void *>(GetProcAddress(controls, "TaskDialogIndirect"))) : nullptr;

    std::vector<Choice> all = choices(file);
    std::vector<TASKDIALOG_BUTTON> radio;
    for (size_t i = 0; i < all.size(); i++) radio.push_back({static_cast<int>(100 + i), all[i].name.c_str()});
    radio.push_back({99, kOther[language()]});
    wchar_t keep[100];
    const wchar_t *ext = PathFindExtensionW(file);
    wsprintfW(keep, kAlways[language()], ext);
    const wchar_t *name = PathFindFileNameW(file);
    TASKDIALOGCONFIG d{};
    d.cbSize = sizeof d;
    d.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | (language() == 1 ? TDF_RTL_LAYOUT : 0);
    d.dwCommonButtons = TDCBF_OK_BUTTON | TDCBF_CANCEL_BUTTON;
    d.pszWindowTitle = name;
    d.pszMainInstruction = kAsk[language()];
    d.pRadioButtons = radio.data();
    d.cRadioButtons = static_cast<UINT>(radio.size());
    d.pszVerificationText = *ext ? keep : nullptr;
    int button = 0, chosen = 0;
    BOOL ever = FALSE;
    int result = 1;
    if (dialog && SUCCEEDED(dialog(&d, &button, &chosen, &ever)) && button == IDOK) {
        Choice c;
        if (chosen == 99) c.program = browse(L"*.exe\0*.exe\0", L"%ProgramFiles%");
        else if (chosen >= 100) c = all[static_cast<size_t>(chosen - 100)];
        if (chosen != 99 || !c.program.empty()) {
            if (ever) always(file, c);
            result = c.program.empty() ? !ui::to_android(L"open", file) : !start(c.program, c.before + quoted(file), file);
        }
    }
    if (cookie) DeactivateActCtx(0, cookie);
    CoUninitialize();
    return result;
}

// ---- Settings ----

int background(const wchar_t *file) {
    std::wstring path(file);
    return SystemParametersInfoW(SPI_SETDESKWALLPAPER, 0, path.data(), SPIF_UPDATEINIFILE | SPIF_SENDCHANGE) ? 0 : 1;
}

int settings(const wchar_t *uri) {
    // By how the page's name begins. "" is the menu of the app: it has the size of what is on the screen.
    static const struct { const wchar_t *page, *file, *args; } kPages[] = {
        {L"display", L"", nullptr}, {L"screenrotation", L"", nullptr}, {L"nightlight", L"", nullptr},
        {L"personalization", nullptr, nullptr}, {L"themes", nullptr, nullptr},  // the picture of the desktop
        {L"appsfeatures", L"control.exe", L"appwiz.cpl"}, {L"optionalfeatures", L"control.exe", L"appwiz.cpl"},
        {L"network", L"control.exe", L"ncpa.cpl"}, {L"sound", L"control.exe", L"mmsys.cpl"}, {L"apps-volume", L"control.exe", L"mmsys.cpl"},
        {L"dateandtime", L"control.exe", L"timedate.cpl"}, {L"region", L"control.exe", L"intl.cpl"},
        {L"mouse", L"control.exe", L"main.cpl"}, {L"about", L"control.exe", L"sysdm.cpl"}, {L"power", L"control.exe", L"powercfg.cpl"},
        {L"easeofaccess", L"control.exe", L"/name Microsoft.EaseOfAccessCenter"}, {L"fonts", L"control.exe", L"fonts"},
    };
    const wchar_t *page = StrChrW(uri, L':');
    page = page ? page + 1 : L"";
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    const wchar_t *file = L"control.exe", *args = L"";
    for (const auto &p : kPages)
        if (!StrCmpNIW(page, p.page, lstrlenW(p.page))) {
            file = p.file;
            args = p.args;
            break;
        }
    if (!file) {
        SetProcessDPIAware();
        std::wstring path = browse(L"*.jpg *.png *.bmp\0*.jpg;*.jpeg;*.png;*.bmp;*.gif;*.tif;*.tiff\0", L"%SystemRoot%\\Web\\Wallpaper");
        CoUninitialize();
        return path.empty() ? 0 : background(path.c_str());
    }
    const bool ok = *file ? start(file, args, L"") : ui::to_android(L"menu", L"") || start(L"control.exe", L"", L"");
    CoUninitialize();
    return ok ? 0 : 1;
}

}
