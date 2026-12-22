// node --test 7tv.test.js     |     node 7tv.test.js --live (public APIs only)
const test = require("node:test");
const assert = require("node:assert/strict");
const { readFileSync } = require("node:fs");
const vm = require("node:vm");
const { createHash } = require("node:crypto");
const source = readFileSync(__dirname + "/7tv.js", "utf8");
const setId = "01HR0A9WTG00080D3E3JW47HDA";
const id = "01HE3BAWE0000DR138X30ZQKE6";
const cdn = "https://cdn.7tv.app/emote/" + id + "/";
const emote = { id, name: "hiii", data: { host: { files: [{ name: "3x.avif" }] } } };
const set = { id: setId, name: "Demo", emotes: [emote] };

function app(store = new Map(), native) {
  const a = { store, posts: [], here: { channelId: "123", userId: "5" }, requests: [] };
  const phoenix = {
    native, onUnload(fn) { a.unload = fn; }, sleep: async () => {},
    storage: store, here: () => ({ ...a.here }),
    settings: { define: specs => a.settings = { replace: specs.replace.default } },
    messages: { onSend: fn => a.transform = fn },
    ui: {
      addComposerButton: opts => a.open = () => opts.onPress({ channelId: null }),
      showFloatingPanel(opts) {
        a.sections = opts.sections;
        return { update: opts => a.sections = opts.sections, close: () => a.sections = [] };
      },
      notify(opts) { a.preview = opts.image; return () => a.preview = null; },
      toast: text => a.toast = text, choose: async () => 0,
    },
    fetch: async url => {
      a.requests.push(url);
      if (a.live) {
        const r = await fetch(url);
        const json = await r.json();
        return { ok: r.ok, status: r.status, json: () => json };
      }
      if (a.fail) return { ok: false, status: 503 };
      return { ok: true, json: () => url.includes("ivr.fi") ? [{ login: "avice", id: "215363437" }]
        : url.includes("/users/") ? { emote_set: set } : a.data || set };
    },
    discord: { post: async (path, payload) => {
      a.posts.push({ path, payload });
      return { ok: !a.rejected, status: a.rejected ? 403 : 200 };
    } },
  };
  vm.runInNewContext(source, { phoenix });
  a.buttons = () => a.sections.flatMap(s => s.buttons || []);
  a.press = label => {
    const match = a.buttons().find(b => b.label === label);
    assert.ok(match, label + " missing in " + JSON.stringify(a.sections));
    return match.onPress();
  };
  a.type = text => a.sections.find(s => s.type === "field").onInput(text);
  a.add = async (text = "avice") => {
    a.press("Наборы");
    a.type(text);
    await a.press("Добавить набор");
  };
  a.opened = a.open();
  return a;
}

test("Twitch, set link, duplicate, invalid link, failed refresh, remove", async () => {
  const a = app();
  await a.add();
  assert.deepEqual(a.requests, ["https://api.ivr.fi/v2/twitch/user?login=avice",
    "https://7tv.io/v3/users/twitch/215363437"]);
  await a.add("https://7tv.app/emote-sets/" + setId + "/?ref=test");
  assert.equal(a.requests.at(-1), "https://7tv.io/v3/emote-sets/" + setId);
  assert.equal(a.store.get("sets").length, 1);
  await a.add("https://evil.example/emote-sets/" + setId);
  assert.equal(a.requests.length, 3);
  a.fail = true;
  await a.press("Обновить");
  assert.match(a.sections.find(s => s.type === "notice").text, /503/);
  assert.equal(a.transform("hiii"), cdn + "3x.avif");
  await a.press("Убрать");
  assert.equal(a.transform("hiii"), undefined);
});

test("only a standalone emote counts as a use, respecting case and opt-out", async () => {
  const a = app();
  await a.add();
  const plain = "Hiii xhiii hiii! <:hiii:123> https://example.org/hiii [see hiii here](https://example.org) " +
    "\x60hiii\x60 \x60\x60\x60js\n hiii \n\x60\x60\x60";
  for (const text of [plain, "Hiii", "hiii!", "xhiii", "hiii привет", "я hiii тут",
    "привет hiii", "hiii hiii", "hiii\nhiii", "слово\thiii", "/command hiii",
    "`hiii`", "<:hiii:123>", "https://example.org/hiii", "   "]) {
    assert.equal(a.transform(text), undefined, text);
  }
  assert.equal(a.store.has("recent"), false);
  const link = cdn + "3x.avif";
  assert.equal(a.transform("hiii"), link);
  assert.equal(a.transform("  hiii \n"), link);
  assert.equal(a.store.get("recent").length, 1);
  a.press("Наборы");
  a.sections.find(s => s.type === "switch").onToggle(false);
  assert.equal(a.transform("hiii"), undefined);
  assert.equal(a.posts.length, 0);
});

test("search, preview, favorites across reloads, channel guard, explicit send", async () => {
  const a = app();
  await a.add();
  a.type("HI");
  a.sections.find(s => s.type === "switch").onToggle(true);
  a.press("hiii");
  assert.equal(a.preview, cdn + "2x.webp");
  a.press("☆ В избранное");
  assert.equal(a.posts.length, 0);
  a.sections.find(s => s.type === "switch").onToggle(false);
  a.here.channelId = "42";
  await a.press("hiii");
  assert.equal(a.posts.length, 0);
  a.open();
  a.here.userId = "6";
  await a.press("hiii");
  assert.equal(a.posts.length, 0);
  const b = app(a.store);
  b.press("★ Избранное");
  b.rejected = true;
  await b.press("hiii");
  assert.match(b.toast, /403/);
  assert.equal(b.store.has("recent"), false);
  b.rejected = false;
  await Promise.all([b.press("hiii"), b.press("hiii")]);
  assert.equal(b.posts.length, 2);
  assert.equal(b.posts[1].path, "/channels/123/messages");
  assert.equal(b.posts[1].payload.content, cdn + "3x.avif");
  b.open();
  b.press("Недавние");
  b.sections.find(s => s.type === "switch").onToggle(true);
  b.press("hiii");
  b.press("★ Убрать");
  assert.equal(b.store.get("stars").length, 0);
});

test("all aliases in one scroll, invalid IDs, fallback and 30 most recent", async () => {
  const a = app();
  a.data = { ...set, emotes: Array.from({ length: 35 }, (_, i) => ({
    id: String(i).padStart(24, "0"), name: "alias" + i,
    data: { host: { files: [{ name: "2x.webp" }] } },
  })).concat({ ...emote, id: "../bad" }) };
  await a.add(setId);
  assert.equal(a.buttons().filter(b => b.label.startsWith("alias")).length, 35);
  assert.ok(!a.buttons().some(b => b.label.includes("Далее")));
  assert.ok(a.buttons().some(b => b.label === "alias34"));
  assert.equal(a.transform("hiii"), undefined);
  for (let i = 0; i < 35; i++) assert.match(a.transform("alias" + i), /2x.webp$/);
  assert.equal(a.store.get("recent").length, 30);
  assert.equal(a.store.get("recent")[0].name, "alias34");
});

test("native picker matches DLL, keeps old aliases, accepts only valid selections", async () => {
  const dll = readFileSync(__dirname + "/7tv-picker.dll");
  const hash = createHash("sha256").update(dll).digest("hex");
  assert.ok(source.includes('const pickerHash = "' + hash + '";'));
  assert.ok(dll.includes(Buffer.from("d2d1.dll")));
  assert.ok(!dll.includes(Buffer.from("WebView2")));
  const store = new Map([["sets", [{ id: setId, title: "avice", emotes: [
    { id, name: "myAlias", file: "3x.avif" },
  ] }]]]);
  const events = ["ready", "send:999", "send:-1", "favorite:0", "send:0", "closed"];
  let model, update, closed = false;
  const a = app(store, {
    load: async (_, pinned) => { assert.equal(pinned, hash); return 0; },
    call(lib, name, value) {
      assert.equal(lib, 0);
      if (name === "picker_open") { model = JSON.parse(value); return "ok"; }
      if (name === "picker_poll") return events.shift() || "closed";
      if (name === "picker_update") update = JSON.parse(value);
      if (name === "picker_close") closed = true;
    },
  });
  await a.opened;
  assert.equal(model.items[0].name, "myAlias");
  assert.equal(model.items[0].set, "avice");
  assert.deepEqual(update.stars, [0]);
  assert.equal(a.posts.length, 1);
  assert.equal(a.posts[0].payload.content, cdn + "3x.avif");
  assert.ok(closed);
  assert.equal(store.get("recent")[0].id, id);
});

test("missing DLL opens the scrolling fallback without sending", async () => {
  const a = app(new Map([["sets", [set]]]), { load: async () => { throw Error("missing"); } });
  await a.opened;
  assert.match(a.toast, /Direct2D/);
  assert.ok(a.buttons().some(b => b.label === emote.name));
  assert.equal(a.posts.length, 0);
});

if (process.argv.includes("--live")) test("public Twitch → 7TV → set → CDN", async () => {
  const a = app();
  a.live = true;
  await a.add();
  assert.ok(a.store.get("sets")?.length, JSON.stringify(a.sections));
  const first = a.store.get("sets")[0];
  await a.add("https://7tv.app/emote-sets/" + first.id);
  assert.ok(a.sections.some(s => s.type === "select"), JSON.stringify(a.sections));
  assert.equal(a.store.get("sets").length, 1);
  const current = a.store.get("sets")[0];
  const item = current.emotes[0];
  assert.ok(current.emotes.some(e => e.author));
  a.type(item.name);
  a.sections.find(s => s.type === "switch").onToggle(true);
  a.press(item.name);
  const link = a.transform(item.name);
  assert.ok(link.startsWith("https://cdn.7tv.app/emote/"));
  for (const url of [link, a.preview]) {
    const response = await fetch(url);
    assert.equal(response.ok, true);
    assert.match(response.headers.get("content-type"), /^image\//);
    assert.ok((await response.arrayBuffer()).byteLength);
  }
  console.log(current.title, current.emotes.length, item.name, item.file);
  assert.equal(a.posts.length, 0);
});
