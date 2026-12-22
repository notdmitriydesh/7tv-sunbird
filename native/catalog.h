#pragma once
using namespace winrt::Windows::Data::Json;
using Rect = D2D1_RECT_F;
using D2D1::RectF;
using D2D1::ColorF;

struct Item { std::wstring id, name, author, set; };
struct Group { std::wstring title; std::vector<int> indices; };
struct Catalog {
    std::vector<Item> items;
    std::vector<Group> groups;
    std::vector<int> favorites, recent, visible;
    std::unordered_set<std::wstring> stars;
    int tab = 0, group = 0, scroll = 0, hover = -1;
    int height = 516;
    bool sending = false;
    static constexpr int columns = 7, top = 117, step = 46, width = 364;

    std::vector<int> indices(JsonArray const& a) const {
        std::vector<int> out;
        for (auto const& n : a) {
            double i = n.GetNumber();
            if (i >= 0 && i < items.size() && i == int(i)) out.push_back(int(i));
        }
        return out;
    }
    void setStars(JsonArray const& a) {
        favorites = indices(a);
        stars.clear();
        for (int i : favorites) stars.insert(items[i].id);
    }
    void parse(const std::wstring& json) {
        auto model = JsonObject::Parse(json);
        for (auto const& entry : model.GetNamedArray(L"items")) {
            auto obj = entry.GetObject();
            items.push_back({obj.GetNamedString(L"id").c_str(), obj.GetNamedString(L"name").c_str(),
                obj.GetNamedString(L"author", L"").c_str(), obj.GetNamedString(L"set", L"7TV").c_str()});
        }
        for (auto const& entry : model.GetNamedArray(L"groups")) {
            auto obj = entry.GetObject();
            groups.push_back({obj.GetNamedString(L"title").c_str(), indices(obj.GetNamedArray(L"indices"))});
        }
        if (groups.empty()) throw std::invalid_argument("empty groups");
        double g = model.GetNamedNumber(L"group");
        if (g >= 0 && g < groups.size()) group = int(g);
        recent = indices(model.GetNamedArray(L"recent"));
        setStars(model.GetNamedArray(L"stars"));
    }
    int bottom() const { return height - 9; }
    int limit() const { return std::max(0, int((visible.size()+columns-1)/columns)*step - bottom() + top); }
    int first() const { return scroll / step * columns; }
    int last() const { return std::min(int(visible.size()), ((scroll + bottom() - top + step-1)/step)*columns); }
    void filter(const std::wstring& term) {
        visible.clear();
        const auto& src = tab == 1 ? favorites : tab == 2 ? recent : groups[group].indices;
        for (int i : src) {
            if (term.empty() || FindNLSStringEx(LOCALE_NAME_INVARIANT, FIND_FROMSTART | NORM_IGNORECASE,
                items[i].name.c_str(), -1, term.c_str(), -1, nullptr, nullptr, nullptr, 0) >= 0) visible.push_back(i);
        }
        scroll = 0;
        hover = -1;
    }
    Rect tile(int pos) const {
        float x = float(10 + pos % columns * 49), y = float(top + pos / columns * step - scroll);
        return RectF(x, y, x + 45, y + 42);
    }
    int hit(int x, int y) const {
        if (y < top || y >= bottom() || x < 10 || x >= 10 + columns * 49) return -1;
        int pos = (y - top + scroll) / step * columns + (x - 10) / 49;
        Rect cell = tile(pos);
        return pos < int(visible.size()) && x < cell.right && y < cell.bottom ? pos : -1;
    }
};

struct Canvas {
    winrt::com_ptr<ID2D1Factory> factory;
    winrt::com_ptr<IDWriteFactory> fonts;
    winrt::com_ptr<IDWriteTextFormat> normal, bold, caption;
    winrt::com_ptr<ID2D1RenderTarget> target;
    winrt::com_ptr<ID2D1SolidColorBrush> brush;
    std::unordered_map<std::wstring, Animation> images;
    std::shared_ptr<Downloads> downloads = std::make_shared<Downloads>();

    void init() {
        winrt::check_hresult(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory.put()));
        winrt::check_hresult(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(fonts.put())));
        auto format = [&](auto& f, int size, DWRITE_FONT_WEIGHT weight) {
            winrt::check_hresult(fonts->CreateTextFormat(L"Segoe UI", nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
                DWRITE_FONT_STRETCH_NORMAL, float(size), L"ru-ru", f.put()));
            f->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            f->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        };
        format(normal, 14, DWRITE_FONT_WEIGHT_NORMAL);
        format(bold, 14, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        format(caption, 12, DWRITE_FONT_WEIGHT_NORMAL);
    }
    void bind(winrt::com_ptr<ID2D1RenderTarget> rt) {
        images.clear();
        brush = nullptr;
        target = std::move(rt);
        winrt::check_hresult(target->CreateSolidColorBrush(ColorF(0u), brush.put()));
    }
    void sync(const Catalog& c) {
        std::unordered_set<std::wstring> keep;
        std::vector<std::wstring> ids;
        auto add = [&](int i) {
            auto& id = c.items[i].id;
            if (keep.insert(id).second) { ids.push_back(id); images.try_emplace(id); }
        };
        for (int p = c.first(); p < c.last(); ++p) add(c.visible[p]);
        for (auto it = images.begin(); it != images.end();) {
            if (!keep.count(it->first)) it = images.erase(it); else ++it;
        }
        downloads->request(ids);
    }
    bool tick(ULONGLONG now) {
        bool changed = false;
        for (auto& [id, anim] : images) {
            if (!anim.data) {
                auto data = downloads->find(id);
                if (!data) continue;
                anim.init(data);
                changed = true;
            }
            changed |= anim.advance(target.get(), now);
        }
        return changed;
    }
    void box(Rect r, unsigned color, float radius = 6) {
        brush->SetColor(ColorF(color));
        target->FillRoundedRectangle(D2D1::RoundedRect(r, radius, radius), brush.get());
    }
    void text(const std::wstring& str, Rect r, unsigned color, IDWriteTextFormat* font, bool center = true) {
        brush->SetColor(ColorF(color));
        font->SetTextAlignment(center ? DWRITE_TEXT_ALIGNMENT_CENTER : DWRITE_TEXT_ALIGNMENT_LEADING);
        target->DrawText(str.c_str(), UINT32(str.size()), font, r, brush.get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }
    void picture(const Item& item, Rect r) {
        auto it = images.find(item.id);
        if (it == images.end()) return;
        auto& a = it->second;
        if (!a.bitmap) {
            if (a.data) text(item.name, r, 0xbcbac5, caption.get());
            else box(RectF((r.left+r.right)/2-4, (r.top+r.bottom)/2-4,
                (r.left+r.right)/2+4, (r.top+r.bottom)/2+4), 0x45434d, 4);
            return;
        }
        float scale = std::min((r.right-r.left-6)/a.width, (r.bottom-r.top-6)/a.height);
        float w = a.width*scale, h = a.height*scale;
        float x = (r.left+r.right-w)/2, y = (r.top+r.bottom-h)/2;
        target->DrawBitmap(a.bitmap.get(), RectF(x, y, x+w, y+h));
    }
    HRESULT paint(const Catalog& c) {
        constexpr unsigned white = 0xf4f3fa, muted = 0xbbb9c5, gold = 0xffd16b;
        target->BeginDraw();
        target->Clear(ColorF(0x151518u));
        float h = float(c.height), bottom = float(c.bottom());
        auto button = [&](Rect r, const std::wstring& label, bool active, unsigned color = 0xf4f3fa) {
            box(r, active ? 0x6049d7 : 0x28282e);
            text(label, r, color, bold.get());
        };
        button(RectF(10, 9, 65, 41), L"7TV", c.tab == 0);
        button(RectF(70, 9, 108, 41), L"★", c.tab == 1, gold);
        button(RectF(113, 9, 210, 41), L"Недавние", c.tab == 2);
        button(RectF(215, 9, 307, 41), L"Наборы", false);
        button(RectF(317, 9, 354, 41), L"×", false);
        box(RectF(10, 49, 354, 82), 0x0c0c0f);
        text(L"Поиск", RectF(17, 49, 63, 82), muted, caption.get());
        box(RectF(69, 57, 70, 74), 0x45434d, 0);
        std::wstring title = c.tab == 1 ? L"Избранное" : c.tab == 2 ? L"Недавние" : c.groups[c.group].title + L"  ▾";
        text(title, RectF(12, 84, 158, 114), white, bold.get(), false);
        text(c.sending ? L"Отправка…" : L"ПКМ — в избранное", RectF(160, 84, 298, 114), muted, caption.get());
        text(std::to_wstring(c.visible.size()), RectF(298, 84, 354, 114), muted, caption.get());
        target->PushAxisAlignedClip(RectF(0, float(c.top), 364, bottom), D2D1_ANTIALIAS_MODE_ALIASED);
        if (c.visible.empty()) text(L"Здесь пока пусто", RectF(0, 120, 364, bottom), muted, normal.get());
        for (int p = c.first(); p < c.last(); ++p) {
            int i = c.visible[p];
            const auto& item = c.items[i];
            auto r = c.tile(p);
            box(r, c.hover == p ? 0x464055 : 0x212126);
            picture(item, r);
            if (c.stars.count(item.id)) text(L"★", RectF(r.right-15, r.top, r.right, r.top+14), gold, caption.get());
        }
        target->PopAxisAlignedClip();
        if (c.limit()) {
            float length = bottom - c.top;
            float thumb = std::max(18.f, length*length / (length + c.limit()));
            float y = c.top + (length-thumb)*c.scroll/c.limit();
            box(RectF(356, y, 360, y+thumb), 0x716d80, 2);
        }
        if (c.hover >= 0 && c.hover < int(c.visible.size())) {
            auto r = c.tile(c.hover);
            auto& item = c.items[c.visible[c.hover]];
            float x = std::clamp(r.left-58, 6.f, 194.f);
            float y = r.top > 186 ? r.top-180 : std::min(r.bottom+6, h-176);
            box(RectF(x-1, y-1, x+165, y+175), 0x55515e, 9);
            box(RectF(x, y, x+164, y+174), 0x19191d, 8);
            picture(item, RectF(x+7, y+5, x+157, y+100));
            text(item.name, RectF(x+5, y+100, x+159, y+125), white, bold.get());
            text(item.author.empty() ? L"7TV" : L"от " + item.author, RectF(x+5, y+125, x+159, y+145), muted, caption.get());
            text(item.set, RectF(x+5, y+145, x+159, y+166), 0xc1b4ff, caption.get());
        }
        return target->EndDraw();
    }
};
