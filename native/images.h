#pragma once
#include <winhttp.h>
#include <webp/demux.h>
#include <condition_variable>
#include <unordered_map>
#include <unordered_set>
#include <vector>

using Bytes = std::vector<uint8_t>;
using Blob = std::shared_ptr<const Bytes>;
using Internet = std::unique_ptr<void, decltype(&WinHttpCloseHandle)>;

struct Cdn {
    Internet http{WinHttpOpen(L"7TV-Sunbird/1.2", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
        nullptr, nullptr, 0), WinHttpCloseHandle};
    Internet connection{nullptr, WinHttpCloseHandle};

    Cdn() {
        if (http) {
            WinHttpSetTimeouts(http.get(), 3500, 3500, 5000, 5000);
            connection.reset(WinHttpConnect(http.get(), L"cdn.7tv.app", INTERNET_DEFAULT_HTTPS_PORT, 0));
        }
    }
    Bytes get(const std::wstring& id) {
        if (!connection || (id.size() != 24 && id.size() != 26) ||
            id.find_first_not_of(L"0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ") != id.npos) return {};
        auto path = L"/emote/" + id + L"/2x.webp";
        Internet req(WinHttpOpenRequest(connection.get(), L"GET", path.c_str(), nullptr,
            nullptr, nullptr, WINHTTP_FLAG_SECURE), WinHttpCloseHandle);
        DWORD disabled = WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_COOKIES;
        DWORD status = 0, len = sizeof status;
        if (!req || !WinHttpSetOption(req.get(), WINHTTP_OPTION_DISABLE_FEATURE, &disabled, sizeof disabled) ||
            !WinHttpSendRequest(req.get(), nullptr, 0, nullptr, 0, 0, 0) ||
            !WinHttpReceiveResponse(req.get(), nullptr) ||
            !WinHttpQueryHeaders(req.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                nullptr, &status, &len, nullptr) || status != 200) return {};
        Bytes result;
        uint8_t buf[16384];
        DWORD n = 0;
        while (WinHttpReadData(req.get(), buf, sizeof buf, &n)) {
            if (!n) return result;
            if (result.size() + n > 2 * 1024 * 1024) break;
            result.insert(result.end(), buf, buf + n);
        }
        return {};
    }
};

// Keep compressed bytes for this popup only. Scrolling replaces stale pending requests.
struct Downloads {
    std::mutex lock;
    std::condition_variable wake;
    std::deque<std::wstring> queue;
    std::unordered_set<std::wstring> busy;
    std::unordered_map<std::wstring, Blob> cache;
    std::deque<std::wstring> order;
    size_t size = 0;
    bool stopped = false;

    void close() {
        { std::lock_guard guard(lock); stopped = true; }
        wake.notify_all();
    }
    void run() {
        Cdn cdn;
        for (;;) {
            std::wstring id;
            {
                std::unique_lock guard(lock);
                wake.wait(guard, [&] { return stopped || !queue.empty(); });
                if (stopped) return;
                id = std::move(queue.front());
                queue.pop_front();
                busy.insert(id);
            }
            auto bytes = std::make_shared<Bytes>(cdn.get(id));
            std::lock_guard guard(lock);
            busy.erase(id);
            size += bytes->size();
            cache.emplace(id, bytes);
            order.push_back(id);
            while (order.size() > 160 || size > 16 * 1024 * 1024) {
                size -= cache.at(order.front())->size();
                cache.erase(order.front());
                order.pop_front();
            }
        }
    }
    void request(const std::vector<std::wstring>& ids) {
        std::lock_guard guard(lock);
        queue.clear();
        for (auto& id : ids) {
            if (!cache.count(id) && !busy.count(id)) queue.push_back(id);
        }
        wake.notify_all();
    }
    Blob find(const std::wstring& id) {
        std::lock_guard guard(lock);
        auto it = cache.find(id);
        return it == cache.end() ? nullptr : it->second;
    }
};

struct Animation {
    Blob data;
    std::unique_ptr<WebPAnimDecoder, decltype(&WebPAnimDecoderDelete)> decoder{nullptr, WebPAnimDecoderDelete};
    winrt::com_ptr<ID2D1Bitmap> bitmap;
    int width = 0, height = 0, timestamp = 0;
    ULONGLONG due = 0;
    bool animated = false;

    void init(Blob bytes) {
        data = std::move(bytes);
        if (data->empty() || !WebPGetInfo(data->data(), data->size(), &width, &height) ||
            width > 512 || height > 512 || width * height > 65536) return;
        WebPData raw{data->data(), data->size()};
        WebPAnimDecoderOptions opts{};
        if (!WebPAnimDecoderOptionsInit(&opts)) return;
        opts.color_mode = MODE_bgrA;
        decoder.reset(WebPAnimDecoderNew(&raw, &opts));
        WebPAnimInfo info{};
        if (!decoder || !WebPAnimDecoderGetInfo(decoder.get(), &info) ||
            info.canvas_width != unsigned(width) || info.canvas_height != unsigned(height)) {
            decoder.reset();
            return;
        }
        animated = info.frame_count > 1;
    }
    bool advance(ID2D1RenderTarget* target, ULONGLONG now) {
        if (!decoder || now < due) return false;
        if (!WebPAnimDecoderHasMoreFrames(decoder.get())) {
            WebPAnimDecoderReset(decoder.get());
            timestamp = 0;
        }
        uint8_t* pixels = nullptr;
        int end = 0;
        if (!WebPAnimDecoderGetNext(decoder.get(), &pixels, &end)) { decoder.reset(); return false; }
        due = now + std::clamp(end - timestamp, 20, 60000);
        timestamp = end;
        if (!bitmap) {
            auto props = D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
            target->CreateBitmap(D2D1::SizeU(width, height), pixels, width * 4, props, bitmap.put());
        } else bitmap->CopyFromMemory(nullptr, pixels, width * 4);
        if (!animated) decoder.reset();
        return true;
    }
};
