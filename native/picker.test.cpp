// Offscreen test. No Discord process, desktop window or message send.
#include "picker.cpp"
#include <wincodec.h>
#include <fstream>
#include <cassert>
#include <iostream>

static void check(int argc, char** argv) {
    // Exercise the real HWND render target without showing or activating a window.
    HWND host = CreateWindowEx(0, L"STATIC", L"", WS_POPUP, 0, 0, 1000, 800, nullptr, nullptr, GetModuleHandle(nullptr), nullptr);
    assert(host);
    {
        auto session = std::make_shared<Session>();
        session->update = LR"({"items":[{"id":"a","name":"A"},{"id":"b","name":"B"}],"groups":[{"title":"All","indices":[1,0]}],"stars":[],"recent":[],"group":0})";
        Picker picker{session, host};
        picker.create();
        assert(picker.window && picker.search && !IsWindowVisible(picker.window));
        winrt::check_hresult(picker.canvas.paint(picker.catalog));
        auto tile = MAKELPARAM(picker.px(23), picker.px(130));
        auto other = MAKELPARAM(picker.px(70), picker.px(130));
        picker.handle(WM_LBUTTONDOWN, 0, tile);
        picker.handle(WM_LBUTTONUP, 0, other);
        assert(session->events.empty());
        picker.handle(WM_RBUTTONDOWN, 0, tile);
        assert(session->events.size() == 1 && session->events.front() == "favorite:1");
        for (int i = 0; i < 2; ++i) {
            picker.handle(WM_LBUTTONDOWN, 0, tile);
            picker.handle(WM_LBUTTONUP, 0, tile);
        }
        assert(session->events.size() == 2 && session->events.back() == "send:1");
        session->update = LR"({"retry":true})";
        picker.tick();
        picker.handle(WM_LBUTTONDOWN, 0, other);
        picker.handle(WM_LBUTTONUP, 0, other);
        assert(session->events.size() == 3 && session->events.back() == "send:0");
    }
    DestroyWindow(host);
    Catalog c;
    Canvas canvas;
    canvas.init();
    auto wic = winrt::create_instance<IWICImagingFactory>(CLSID_WICImagingFactory);
    winrt::com_ptr<IWICBitmap> surface;
    winrt::check_hresult(wic->CreateBitmap(c.width, c.height, GUID_WICPixelFormat32bppPBGRA,
        WICBitmapCacheOnLoad, surface.put()));
    winrt::com_ptr<ID2D1RenderTarget> rt;
    winrt::check_hresult(canvas.factory->CreateWicBitmapRenderTarget(surface.get(),
        D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE, D2D1::PixelFormat(
            DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96), rt.put()));
    canvas.bind(rt);
    c.parse(LR"({"items":[{"id":"01HE3BAWE0000DR138X30ZQKE6","name":"hiii","author":"OcKBePHuTeJlb","set":"avice"},
        {"id":"01HDXH46PG000DR138X30ZPN7N","name":"okak"}],"groups":[{"title":"avice","indices":[0,1,9]}],
        "stars":[1],"recent":[0],"group":0})");
    c.filter(L"HI");
    assert(c.visible.size() == 1 && c.hit(12,118) == 0 && c.hit(59,118) == -1);
    c.tab = 1; c.filter(L""); assert(c.visible == c.favorites);
    c.tab = 2; c.filter(L""); assert(c.visible == c.recent);
    c.tab = 0; c.filter(L""); assert(c.visible.size() == 2);
    canvas.sync(c);
    Cdn cdn;
    for (auto& e : c.items) {
        auto data = cdn.get(e.id);
        if (data.empty()) throw std::runtime_error("7TV CDN did not return WebP");
        canvas.downloads->cache[e.id] = std::make_shared<Bytes>(std::move(data));
    }
    assert(canvas.tick(1000));
    auto& anim = canvas.images.at(c.items[0].id);
    auto& still = canvas.images.at(c.items[1].id);
    assert(anim.animated && anim.bitmap && !still.animated && still.bitmap);
    auto pixels = [&] {
        winrt::check_hresult(canvas.paint(c));
        Bytes bytes(c.width*c.height*4);
        winrt::check_hresult(surface->CopyPixels(nullptr,c.width*4,UINT(bytes.size()),bytes.data()));
        return bytes;
    };
    auto before = pixels();
    assert(canvas.tick(anim.due));
    assert(pixels() != before);
    c.hover = 1;
    auto preview = pixels();
    c.hover = -1;
    assert(pixels() != preview);
    c.visible.resize(973, 0);
    c.scroll = c.limit();
    assert(c.last() == 973 && c.first() > 900);
    std::cout << "OK: D2D offscreen, WebP animation and static image, hover, search, tabs and scroll.\n";

    if (argc == 3) {
        std::ifstream input(argv[1], std::ios::binary);
        std::string json((std::istreambuf_iterator<char>(input)), {});
        Catalog live;
        live.parse(wide(json.data(), json.size()));
        live.filter(L"");
        canvas.sync(live);
        std::vector<std::thread> workers;
        for (int i=0; i<4; ++i) workers.emplace_back([&]{canvas.downloads->run();});
        for (int i=0; i<300; ++i) {
            canvas.tick(GetTickCount64());
            if (std::all_of(canvas.images.begin(), canvas.images.end(), [](auto& pair){return bool(pair.second.data);})) break;
            Sleep(50);
        }
        canvas.downloads->close();
        for (auto& t : workers) t.join();
        canvas.tick(GetTickCount64());
        live.hover = 31;
        winrt::check_hresult(canvas.paint(live));
        Bytes bytes(live.width*live.height*4);
        winrt::check_hresult(surface->CopyPixels(nullptr,live.width*4,UINT(bytes.size()),bytes.data()));
        std::ofstream file(argv[2], std::ios::binary);
        file.write(reinterpret_cast<char*>(bytes.data()), bytes.size());
        std::cout << live.items.size() << " items, " << canvas.images.size() << " in viewport, "
                  << std::count_if(canvas.images.begin(),canvas.images.end(),[](auto& pair){return bool(pair.second.bitmap);}) << " loaded.\n";
    }
}
int main(int argc, char** argv) {
    winrt::init_apartment(winrt::apartment_type::single_threaded);
    try { check(argc, argv); }
    catch (const winrt::hresult_error& e) { std::wcerr << e.message().c_str(); return 1; }
    catch (const std::exception& e) { std::cerr << e.what(); return 1; }
    winrt::uninit_apartment();
}
