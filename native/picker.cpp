#define UNICODE
#define NOMINMAX
#include <windows.h>
#include <roapi.h>
#include <windowsx.h>
#include <d2d1.h>
#include <dwrite.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Data.Json.h>
#include <algorithm>
#include <atomic>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include "images.h"
#include "catalog.h"
using Reply = void (*)(void*, const char*, size_t);
#define EXPORT extern "C" __declspec(dllexport)
extern "C" IMAGE_DOS_HEADER __ImageBase;

namespace {
struct Session {
    std::mutex lock;
    std::atomic<bool> stop{false};
    std::deque<std::string> events;
    std::wstring update;
    void emit(std::string s) {
        std::lock_guard guard(lock);
        if (events.size() < 32) events.push_back(std::move(s));
    }
};
std::mutex currentLock;
std::shared_ptr<Session> current;

std::wstring wide(const char* bytes, size_t n) {
    if (!n || n > INT_MAX) return {};
    int len = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes, int(n), nullptr, 0);
    std::wstring s(len, 0);
    if (len) MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes, int(n), s.data(), len);
    return s;
}

struct Picker {
    std::shared_ptr<Session> session;
    HWND owner, window = nullptr, search = nullptr;
    HFONT font = nullptr;
    HBRUSH field = nullptr;
    Catalog catalog;
    Canvas canvas;
    int dpi = 96;
    bool failed = false, tracking = false;
    int wheel = 0;
    int px(int dip) const { return MulDiv(dip, dpi, 96); }
    int dip(int pixels) const { return MulDiv(pixels, 96, dpi); }
    ~Picker() {
        canvas.downloads->close();
        if (window) DestroyWindow(window);
        if (font) DeleteObject(font);
        if (field) DeleteObject(field);
    }
    void invalidate() { InvalidateRect(window, nullptr, FALSE); }
    void refresh() {
        canvas.sync(catalog);
        canvas.tick(GetTickCount64());
        invalidate();
    }
    void filter() {
        wchar_t term[128]{};
        GetWindowText(search, term, 128);
        catalog.filter(term);
        refresh();
    }
    void move(int pos) {
        catalog.scroll = std::clamp(pos, 0, catalog.limit());
        catalog.hover = -1;
        refresh();
    }
    void changeTab(int tab) {
        catalog.tab = tab;
        SetWindowText(search, L"");
        filter();
    }
    void chooseGroup() {
        HMENU menu = CreatePopupMenu();
        if (!menu) return;
        for (size_t i = 0; i < catalog.groups.size(); ++i) {
            AppendMenu(menu, MF_STRING | (int(i) == catalog.group ? MF_CHECKED : 0), i + 1, catalog.groups[i].title.c_str());
        }
        POINT anchor{px(10), px(114)};
        ClientToScreen(window, &anchor);
        int result = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY, anchor.x, anchor.y, 0, window, nullptr);
        DestroyMenu(menu);
        if (result > 0 && result <= int(catalog.groups.size())) {
            catalog.group = result-1;
            changeTab(0);
        }
    }
    void action(int pos, bool send) {
        if (pos < 0 || pos >= int(catalog.visible.size()) || catalog.sending) return;
        catalog.sending = send;
        session->emit((send ? "send:" : "favorite:") + std::to_string(catalog.visible[pos]));
        invalidate();
    }
    int pressed = -1;
    void click(int x, int y) {
        auto& c = catalog;
        if (y >= 9 && y < 41 && x >= 317) { session->stop = true; return; }
        if (c.sending) return;
        if (y >= 9 && y < 41) {
            if (x >= 10 && x < 65) changeTab(0);
            else if (x >= 70 && x < 108) changeTab(1);
            else if (x >= 113 && x < 210) changeTab(2);
            else if (x >= 215 && x < 307) session->emit("sets");
        } else if (y >= 84 && y < 115 && c.tab == 0) chooseGroup();
        else if (x >= 353 && y >= c.top && y < c.bottom() && c.limit()) {
            SetCapture(window);
            drag(y);
        } else {
            const int pos = c.hit(x, y);
            if (pos >= 0) {
                pressed = c.visible[pos];
                SetCapture(window);
            }
        }
    }
    void drag(int y) {
        auto& c = catalog;
        int dy = c.bottom() - c.top;
        int thumb = std::max(18, dy*dy / (dy+c.limit()));
        move(MulDiv(y - c.top - thumb/2, c.limit(), std::max(1, dy-thumb)));
    }
    void bind() {
        RECT area{};
        GetClientRect(window, &area);
        winrt::com_ptr<ID2D1HwndRenderTarget> target;
        auto props = D2D1::RenderTargetProperties();
        props.dpiX = props.dpiY = float(dpi);
        auto hwndProps = D2D1::HwndRenderTargetProperties(window, D2D1::SizeU(area.right, area.bottom));
        winrt::check_hresult(canvas.factory->CreateHwndRenderTarget(props, hwndProps, target.put()));
        canvas.bind(target.as<ID2D1RenderTarget>());
        refresh();
    }
    void tick() {
        if (session->stop || !IsWindow(owner) || IsIconic(owner)) { PostQuitMessage(0); return; }
        std::wstring update;
        { std::lock_guard guard(session->lock); update.swap(session->update); }
        if (!update.empty()) {
            auto model = JsonObject::Parse(update);
            if (model.HasKey(L"stars")) {
                catalog.setStars(model.GetNamedArray(L"stars"));
                if (catalog.tab == 1) filter();
            }
            if (model.HasKey(L"retry")) catalog.sending = false;
            invalidate();
        }
        if (canvas.tick(GetTickCount64())) invalidate();
    }
    LRESULT handle(UINT msg, WPARAM wp, LPARAM lp) {
        auto& c = catalog;
        switch (msg) {
        case WM_ERASEBKGND: return 1;
        case WM_CLOSE: case WM_DESTROY: PostQuitMessage(0); return 0;
        case WM_ACTIVATE:
            if (LOWORD(wp) == WA_INACTIVE) PostQuitMessage(0);
            return 0;
        case WM_TIMER: tick(); return 0;
        case WM_COMMAND:
            if (HIWORD(wp) == EN_CHANGE && HWND(lp) == search && !c.sending) filter();
            return 0;
        case WM_CTLCOLOREDIT:
            SetTextColor(HDC(wp), RGB(240,240,246));
            SetBkColor(HDC(wp), RGB(12,12,15));
            return LRESULT(field);
        case WM_MOUSEWHEEL:
            wheel += GET_WHEEL_DELTA_WPARAM(wp);
            move(c.scroll - wheel / WHEEL_DELTA * c.step * 2);
            wheel %= WHEEL_DELTA;
            return 0;
        case WM_MOUSEMOVE: {
            int x = dip(GET_X_LPARAM(lp)), y = dip(GET_Y_LPARAM(lp));
            if (GetCapture() == window && pressed < 0) { drag(y); return 0; }
            if (!tracking) {
                TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, window, 0};
                tracking = TrackMouseEvent(&t) != FALSE;
            }
            int hit = c.hit(x,y);
            if (c.hover != hit) { c.hover = hit; invalidate(); }
            SetCursor(LoadCursor(nullptr, hit >= 0 || y < 115 || y > c.bottom() ? IDC_HAND : IDC_ARROW));
            return 0;
        }
        case WM_MOUSELEAVE: tracking = false; c.hover = -1; invalidate(); return 0;
        case WM_LBUTTONDOWN: click(dip(GET_X_LPARAM(lp)), dip(GET_Y_LPARAM(lp))); return 0;
        case WM_CAPTURECHANGED: pressed = -1; return 0;
        case WM_LBUTTONUP: {
            if (GetCapture() != window) return 0;
            const int pos = c.hit(dip(GET_X_LPARAM(lp)), dip(GET_Y_LPARAM(lp)));
            const bool same = pos >= 0 && pressed == c.visible[pos];
            ReleaseCapture();
            if (same) action(pos, true);
            return 0;
        }
        case WM_RBUTTONDOWN:
            if (GetCapture() != window) action(c.hit(dip(GET_X_LPARAM(lp)), dip(GET_Y_LPARAM(lp))), false);
            return 0;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            BeginPaint(window, &ps);
            HRESULT hr = canvas.target ? canvas.paint(c) : S_OK;
            EndPaint(window, &ps);
            if (hr == D2DERR_RECREATE_TARGET) bind();
            else winrt::check_hresult(hr);
            return 0;
        }
        }
        return DefWindowProc(window, msg, wp, lp);
    }
    static LRESULT CALLBACK proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        auto self = reinterpret_cast<Picker*>(GetWindowLongPtr(hwnd, GWLP_USERDATA));
        if (!self) return DefWindowProc(hwnd, msg, wp, lp);
        try { return self->handle(msg, wp, lp); }
        catch (...) { self->failed = true; PostQuitMessage(0); return 0; }
    }
    void create() {
        std::wstring initial;
        { std::lock_guard guard(session->lock); initial.swap(session->update); }
        catalog.parse(initial);
        catalog.filter(L"");
        canvas.init();
        auto instance = reinterpret_cast<HMODULE>(&__ImageBase);
        WNDCLASS wc{};
        wc.hInstance = instance;
        wc.lpszClassName = L"Sunbird7TVDirect2D";
        wc.lpfnWndProc = proc;
        if (!RegisterClass(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) winrt::throw_last_error();
        RECT area{};
        if (!GetClientRect(owner, &area)) winrt::throw_last_error();
        POINT anchor{};
        ClientToScreen(owner, &anchor);
        dpi = int(GetDpiForWindow(owner));
        if (dpi < 48) dpi = 96;
        catalog.height = std::clamp(dip(area.bottom) - 112, 300, 516);
        int w = px(catalog.width), h = px(catalog.height);
        int x = anchor.x + std::max(0L, area.right-w-px(24)), y = anchor.y + std::max(0L, area.bottom-h-px(80));
        window = CreateWindowEx(WS_EX_TOOLWINDOW, wc.lpszClassName, L"7TV", WS_POPUP | WS_CLIPCHILDREN,
            x, y, w, h, owner, nullptr, instance, nullptr);
        if (!window) winrt::throw_last_error();
        SetWindowLongPtr(window, GWLP_USERDATA, LONG_PTR(this));
        field = CreateSolidBrush(RGB(12,12,15));
        font = CreateFont(-px(14), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        search = CreateWindowEx(0, L"EDIT", L"", WS_CHILD|WS_VISIBLE|ES_AUTOHSCROLL|WS_TABSTOP,
            px(79), px(56), px(265), px(21), window, nullptr, instance, nullptr);
        if (!search || !SetTimer(window, 1, 32, nullptr)) winrt::throw_last_error();
        SendMessage(search, WM_SETFONT, WPARAM(font), FALSE);
        SendMessage(search, EM_SETLIMITTEXT, 120, 0);
        bind();
    }
    void run() {
        create();
        if (session->stop) return;
        for (int i = 0; i < 4; ++i) std::thread([d = canvas.downloads] {
            try { d->run(); } catch (...) { /* Don't let a worker unwind into the host. */ }
        }).detach();
        ShowWindow(window, SW_SHOW);
        SetFocus(search);
        UpdateWindow(window);
        session->emit("ready");
        MSG m{};
        while (!session->stop && GetMessage(&m, nullptr, 0, 0) > 0) {
            if (m.message == WM_KEYDOWN) {
                auto& c = catalog;
                if (m.wParam == VK_ESCAPE) break;
                if (m.wParam == VK_DOWN || m.wParam == VK_UP) {
                    int pos = c.hover >= 0 ? c.hover + (m.wParam == VK_DOWN ? 1 : -1) : c.first();
                    if (!c.visible.empty()) {
                        pos = std::clamp(pos, 0, int(c.visible.size())-1);
                        auto r = c.tile(pos);
                        if (r.bottom > c.bottom()) move(c.scroll+int(r.bottom)-c.bottom());
                        if (r.top < c.top) move(c.scroll+int(r.top)-c.top);
                        c.hover = pos;
                        invalidate();
                    }
                    continue;
                }
                if (m.wParam == VK_RETURN) {
                    if (!(m.lParam & (1L << 30))) action(c.hover, !(GetKeyState(VK_SHIFT) & 0x8000));
                    continue;
                }
            }
            TranslateMessage(&m);
            DispatchMessage(&m);
        }
        session->emit(failed ? "error" : "closed");
    }
};
}

EXPORT int sunbird_native_init(const unsigned* api) { return api && *api == 1 ? 0 : 1; }

EXPORT void sunbird_native_unload() {
    std::lock_guard guard(currentLock);
    if (current) current->stop = true;
    current.reset();
}

EXPORT void picker_open(const char* data, size_t size, Reply reply, void* slot) {
    HWND parent = GetForegroundWindow();
    DWORD pid = 0;
    GetWindowThreadProcessId(parent, &pid);
    if (!parent || pid != GetCurrentProcessId()) return;
    auto s = std::make_shared<Session>();
    s->update = wide(data, size);
    if (s->update.empty()) return;
    std::lock_guard guard(currentLock);
    if (current) current->stop = true;
    current = s;
    try {
        std::thread([s, parent] {
            if (FAILED(RoInitialize(RO_INIT_SINGLETHREADED))) { s->emit("error"); return; }
            try { Picker{s, parent}.run(); }
            catch (...) { s->emit("error"); }
            RoUninitialize();
        }).detach();
        reply(slot, "ok", 2);
    } catch (...) { current.reset(); }
}

EXPORT void picker_poll(const char*, size_t, Reply reply, void* slot) {
    std::lock_guard guard(currentLock);
    if (!current) { reply(slot, "closed", 6); return; }
    std::lock_guard eventGuard(current->lock);
    if (current->events.empty()) return;
    auto& event = current->events.front();
    reply(slot, event.data(), event.size());
    current->events.pop_front();
}

EXPORT void picker_update(const char* data, size_t size, Reply, void*) {
    std::lock_guard guard(currentLock);
    if (!current) return;
    std::lock_guard eventGuard(current->lock);
    current->update = wide(data, size);
}

EXPORT void picker_close(const char*, size_t, Reply, void*) { sunbird_native_unload(); }
