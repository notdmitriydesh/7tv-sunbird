// @description Смайлики 7TV из наборов Twitch и 7TV. Поиск, избранное и замена слов ссылками.
// @version 1.2.2
// @platform windows-x86_64
// @permissions messages http discord-write native

(() => {
  const { ui, storage } = phoenix;
  const settings = phoenix.settings.define({
    replace: {
      type: "switch", title: "Заменять имена смайликов при отправке", default: true,
      description: "Только если всё сообщение — одно имя смайлика. Регистр важен.",
    },
  });
  const validId = /^(?:[0-9A-HJKMNP-TV-Z]{26}|[a-f\d]{24})$/i;
  const pickerHash = "f0438bb2b76cae957f3b28a760e107a4af847779e5cdd2f9e626f878fb848355";
  /** @typedef {{id: string, name: string, file: string, author?: string}} Emote */
  /** @type {{id: string, title: string, emotes: Emote[]}[]} */
  let sets = storage.get("sets") || [];
  /** @type {Emote[]} */
  let stars = storage.get("stars") || [];
  /** @type {Emote[]} */
  let recent = storage.get("recent") || [];
  /** @type {Phoenix.FloatingPanelHandle | null} */
  let panel;
  let dismissPreview, origin, selected, catalog;
  let tab = "all", query = "", input = sets.length ? "" : "avice";
  let loading = false, sending = false, previewMode = false, error = "";
  let library, picker, failed = false, upgraded = false;
  const byName = new Map();

  function index() {
    byName.clear();
    catalog = sets.flatMap(set => set.emotes);
    for (const emote of catalog) {
      if (!byName.has(emote.name)) byName.set(emote.name, emote);
    }
  }
  index();

  function save(key, value) {
    try {
      storage.set(key, value);
      return true;
    } catch {
      ui.toast("7TV · Не удалось сохранить изменения на диске.");
      return false;
    }
  }

  async function get(url) {
    const response = await phoenix.fetch(url, { redirectHosts: [] });
    if (!response.ok) throw new Error(response.status === 404
      ? "Канал или набор не найден." : "Ошибка сервиса (HTTP " + response.status + ").");
    return response.json();
  }

  async function fetchSet(source) {
    const link = source.match(/^https:\/\/(?:www\.)?7tv\.(?:app|io)\/emote-sets\/([a-z0-9]+)\/?(?:[?#].*)?$/i);
    const id = link ? link[1] : source;
    let data, login;
    if (validId.test(id)) {
      data = await get("https://7tv.io/v3/emote-sets/" + id);
    } else {
      if (!/^[a-z0-9_]{1,25}$/i.test(source)) {
        throw new Error("Введи ник Twitch, ID или ссылку на набор 7TV.");
      }
      login = source.toLowerCase();
      const users = await get("https://api.ivr.fi/v2/twitch/user?login=" + login);
      if (!Array.isArray(users)) throw new Error("Не удалось получить данные Twitch.");
      const user = users.find(u => u.login?.toLowerCase() === login && /^\d+$/.test(u.id));
      if (!user) throw new Error("Канал Twitch не найден.");
      const channel = await get("https://7tv.io/v3/users/twitch/" + user.id);
      if (channel && typeof channel === "object" && "emote_set" in channel) data = channel.emote_set;
    }
    if (!data || !validId.test(data.id) || !Array.isArray(data.emotes)) {
      throw new Error("Нет доступного набора 7TV.");
    }
    const emotes = [];
    for (const { id, name, data: info } of data.emotes) {
      if (!validId.test(id) || typeof name !== "string" || !/^\S{1,100}$/.test(name)) continue;
      const files = info?.host?.files;
      if (!Array.isArray(files)) continue;
      const file = ["3x.avif", "2x.avif", "1x.avif", "3x.webp", "2x.webp", "1x.webp"]
        .find(f => files.some(item => item.name === f));
      if (file) emotes.push({ id, name, file, author: info.owner?.display_name || info.owner?.username || "" });
    }
    if (!emotes.length) throw new Error("Набор пуст или недоступен.");
    return { id: data.id, title: login || data.name || data.id, emotes };
  }

  function url(emote, file = emote.file) {
    return "https://cdn.7tv.app/emote/" + emote.id + "/" + file;
  }

  function remember(emote) {
    const next = [emote, ...recent.filter(e => e.id !== emote.id)].slice(0, 30);
    if (save("recent", next)) recent = next;
    if (panel && tab === "recent") draw();
  }

  phoenix.messages.onSend(text => {
    if (!settings.replace) return;
    const name = text.trim();
    const emote = byName.get(name);
    if (!emote || name.startsWith("/") || /[\s\x60<>\\]|:\/\//.test(name)) return;
    remember(emote);
    return url(emote);
  });

  function clearSelection() {
    dismissPreview?.();
    dismissPreview = selected = null;
  }

  function choose(emote) {
    clearSelection();
    selected = emote;
    draw();
    dismissPreview = ui.notify({
      title: emote.name, body: "7TV · Предпросмотр", durationMs: 8000,
      image: url(emote, "2x.webp"), imageShape: "square",
    });
  }

  function close() {
    if (picker) {
      picker = null;
      if (library != null) phoenix.native.call(library, "picker_close");
    }
    clearSelection();
    panel?.close();
    panel = null;
  }

  async function send(emote) {
    if (sending || (!panel && !picker)) return;
    const here = phoenix.here();
    if (!here.channelId || !here.userId || here.channelId !== origin.channelId || here.userId !== origin.userId) {
      close();
      ui.toast("7TV · Канал или аккаунт изменился. Открой панель заново.");
      return;
    }
    const current = picker || panel;
    sending = true;
    draw();
    try {
      const response = await phoenix.discord.post("/channels/" + here.channelId + "/messages", {
        content: url(emote), allowed_mentions: { parse: [] },
      });
      if (!response.ok) {
        ui.toast("7TV · Discord отклонил отправку (HTTP " + response.status + ").");
        return;
      }
      remember(emote);
      if (current === (picker || panel)) close();
    } catch {
      ui.toast("7TV · Не удалось подтвердить отправку. Проверь чат.");
    } finally {
      sending = false;
      draw();
    }
  }

  function switchTab(value) {
    clearSelection();
    tab = value;
    query = error = "";
    if (panel && tab !== "sets" && phoenix.native && !failed && (sets.length || stars.length || recent.length)) {
      close();
      return openPicker();
    }
    draw();
  }

  async function load(source) {
    if (loading) return;
    loading = true;
    error = "";
    draw();
    try {
      const set = await fetchSet(source.trim());
      const next = sets.slice();
      const i = next.findIndex(s => s.id === set.id);
      if (i < 0) next.push(set);
      else next[i] = { ...set, title: next[i].title };
      if (!save("sets", next)) return;
      sets = next;
      index();
      input = "";
      switchTab(set.id);
      ui.toast("7TV · " + set.title + " · " + set.emotes.length + " смайликов");
    } catch (e) {
      error = e.message || "Не удалось загрузить набор. Проверь подключение.";
    } finally {
      loading = false;
      draw();
    }
  }

  async function remove(set) {
    const answer = await ui.choose({
      title: "Убрать «" + set.title + "»?",
      message: "Избранное и недавние останутся доступны.",
      options: [{ label: "Убрать", danger: true }, "Отмена"],
    });
    if (answer !== 0 || loading) return;
    const next = sets.filter(s => s !== set);
    if (!save("sets", next)) return;
    sets = next;
    index();
    switchTab("all");
  }

  function favorite(emote) {
    const next = stars.some(e => e.id === emote.id)
      ? stars.filter(e => e.id !== emote.id) : [emote, ...stars];
    if (save("stars", next)) stars = next;
    draw();
  }

  const button = (label, onPress, primary = false) => ({ label, onPress, primary });
  /** @returns {{ type: "buttons", buttons: Phoenix.PageButton[] }} */
  const row = (...buttons) => ({ type: "buttons", buttons });
  function sections() {
    /** @type {Phoenix.PageSection[]} */
    const result = [row(
      button("Каталог", () => switchTab("all"), tab === "all" || validId.test(tab)),
      button("★ Избранное", () => switchTab("stars"), tab === "stars"),
      button("Недавние", () => switchTab("recent"), tab === "recent"),
      button("Наборы", () => switchTab("sets"), tab === "sets"),
    )];
    if (tab === "sets") {
      result.push({
        type: "field", title: "Ник Twitch, ссылка или ID набора 7TV", value: input,
        onInput(text) { input = text; },
      });
      if (error) result.push({ type: "notice", title: "Не удалось добавить набор", text: error, variant: "danger" });
      if (loading) result.push({ type: "text", text: "Загрузка набора…" });
      else result.push(row(button("Добавить набор", () => load(input), true)));
      result.push({
        type: "switch", title: "Заменять имена смайликов при отправке", value: settings.replace,
        description: "Только если всё сообщение — одно имя смайлика. Регистр важен.",
        onToggle(on) { settings.replace = on; draw(); },
      });
      for (const set of sets) {
        const actions = [button(set.title + " · " + set.emotes.length, () => switchTab(set.id))];
        if (!loading) actions.push(button("Обновить", () => load(set.id)),
          { ...button("Убрать", () => remove(set)), danger: true });
        result.push(row(...actions));
      }
      return result;
    }

    const set = sets.find(s => s.id === tab);
    if ((tab === "all" || set) && sets.length) {
      result.push({
        type: "select", title: "Набор", value: tab, onChange: switchTab,
        options: [{ label: "Все наборы", value: "all" },
          ...sets.map(s => ({ label: s.title, value: s.id }))],
      });
    }
    result.push({
      type: "field", title: "Поиск", value: query,
      onInput(text) { query = text; clearSelection(); draw(); },
    });
    const source = tab === "stars" ? stars : tab === "recent" ? recent : set?.emotes || catalog;
    const term = query.trim().toLowerCase();
    const matches = term ? source.filter(e => e.name.toLowerCase().includes(term)) : source;
    result.push({
      type: "switch", title: "Просмотр и избранное", value: previewMode,
      description: "Когда выключено, клик сразу отправляет смайлик.",
      onToggle(on) { previewMode = on; clearSelection(); draw(); },
    });
    if (previewMode && selected) {
      const emote = selected;
      const starred = stars.some(e => e.id === emote.id);
      result.push({
        ...row(button(starred ? "★ Убрать" : "☆ В избранное", () => favorite(emote))),
        title: emote.name,
      });
    }
    if (!matches.length) {
      result.push({ type: "text", text: term ? "Ничего не найдено" :
        tab === "all" ? "Добавь первый набор во вкладке «Наборы»." :
        tab === "stars" ? "Выбери смайлик и нажми «В избранное»." : "Здесь появятся отправленные смайлики." });
      return result;
    }
    result.push({ type: "buttons", title: matches.length + " шт.",
      buttons: matches.map(e => button(e.name, () => previewMode ? choose(e) : send(e), e === selected)) });
    return result;
  }

  function draw() {
    panel?.update({ sections: sections() });
  }

  function openPanel() {
    const size = ui.windowSize?.();
    const width = Math.min(440, size?.width || 440);
    panel = ui.showFloatingPanel({
      title: "7TV", sections: sections(), width, maxHeight: 490,
      x: size ? Math.max(0, size.width - width - 24) : 30,
      y: size ? Math.max(40, size.height - 640) : 70,
      onClose() { panel = null; clearSelection(); },
    });
  }

  // Older catalogs have no credits. Keep aliases and membership intact on upgrade.
  async function upgradeCredits() {
    if (upgraded) return;
    upgraded = true;
    for (const set of sets) {
      if (set.emotes[0]?.author !== undefined) continue;
      try {
        const fresh = await fetchSet(set.id);
        const authors = new Map(fresh.emotes.map(e => [e.id, e.author]));
        if (!sets.includes(set)) continue;
        const updated = { ...set, emotes: set.emotes.map(e => ({ ...e, author: authors.get(e.id) || "" })) };
        const next = sets.map(s => s === set ? updated : s);
        if (save("sets", next)) { sets = next; index(); }
      } catch { /* The local catalog still works offline. */ }
    }
  }

  function gridModel() {
    const items = [];
    const groups = [{ title: "Все наборы", indices: [] }];
    const indices = new Map();
    for (const set of sets) {
      const group = { title: set.title, indices: [] };
      for (const e of set.emotes) {
        const i = items.length;
        if (!indices.has(e.id)) indices.set(e.id, i);
        items.push({ ...e, set: set.title });
        groups[0].indices.push(i);
        group.indices.push(i);
      }
      groups.push(group);
    }
    for (const e of [...stars, ...recent]) {
      if (!indices.has(e.id)) indices.set(e.id, items.push(e) - 1);
    }
    const group = sets.findIndex(s => s.id === tab) + 1;
    return { items, groups, group, stars: stars.map(e => indices.get(e.id)),
      recent: recent.map(e => indices.get(e.id)) };
  }

  async function openPicker() {
    const session = picker = {};
    try {
      if (library == null) {
        // Sunbird looks up the pinned local DLL first. No remote binary is published.
        library = await phoenix.native.load("https://7tv-picker.invalid/7tv-picker.dll", pickerHash);
      }
      if (session !== picker) return;
      const model = gridModel();
      const call = (name, data) => phoenix.native.call(library, name, data);
      if (call("picker_open", JSON.stringify(model)) !== "ok") throw new Error("picker_open");
      const deadline = Date.now() + 5000;
      let ready = false;
      while (session === picker) {
        await phoenix.sleep(80);
        if (session !== picker) break;
        const event = call("picker_poll", "");
        if (!event) {
          if (!ready && Date.now() > deadline) throw new Error("timeout");
          continue;
        }
        if (event === "ready") {
          ready = true;
          void upgradeCredits();
          continue;
        }
        if (event === "error") throw new Error("Direct2D");
        if (event === "closed" || event === "sets") {
          close();
          if (event === "sets") { switchTab("sets"); openPanel(); }
          return;
        }
        const match = /^(favorite|send):(\d+)$/.exec(event);
        if (!match) continue;
        const item = model.items[Number(match[2])];
        if (!item) continue;
        if (match[1] === "favorite") {
          favorite(item);
          const positions = stars.map(e => model.items.findIndex(i => i.id === e.id));
          call("picker_update", JSON.stringify({ stars: positions }));
        } else {
          await send(item);
          if (session === picker) call("picker_update", JSON.stringify({ retry: true }));
        }
      }
    } catch {
      if (session !== picker) return;
      close();
      failed = true;
      ui.toast("7TV · Не удалось открыть Direct2D. Включён текстовый каталог.");
      openPanel();
    }
  }

  phoenix.onUnload(close);
  ui.addComposerButton({
    label: "7TV", icon: "res://ic_mana_emoji",
    onPress() {
      if (panel || picker) return close();
      origin = phoenix.here();
      if (!sets.length && !stars.length && !recent.length) tab = "sets";
      else if (phoenix.native && !failed) return openPicker();
      openPanel();
    },
  });
})();
