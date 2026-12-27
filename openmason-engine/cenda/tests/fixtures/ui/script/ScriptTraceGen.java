package com.openmason.engine.ui.script;

import com.openmason.engine.format.omui.OmuiArchive;
import com.openmason.engine.format.omui.UiAnimationClip;
import com.openmason.engine.format.omui.UiBytes;
import com.openmason.engine.format.omui.UiDependency;
import com.openmason.engine.format.omui.UiDiagnostics;
import com.openmason.engine.format.omui.UiDocument;
import com.openmason.engine.format.omui.UiGraph;
import com.openmason.engine.format.omui.UiManifest;
import com.openmason.engine.format.omui.UiNode;
import com.openmason.engine.format.omui.UiStateMachine;
import com.openmason.engine.format.omui.UiStyleSheet;
import com.openmason.engine.format.omui.UiValue;
import com.openmason.engine.format.omui.ValueType;
import com.openmason.engine.format.omui.io.AnimationCodec;
import com.openmason.engine.format.omui.io.StateMachineCodec;
import com.openmason.engine.ui.cenda.LuaValueWriter;
import com.openmason.engine.ui.data.ActionHandler;
import com.openmason.engine.ui.data.ActionSpec;
import com.openmason.engine.ui.data.DataCell;
import com.openmason.engine.ui.data.DataCollection;
import com.openmason.engine.ui.data.DataState;
import com.openmason.engine.ui.data.DataType;
import com.openmason.engine.ui.data.EditPolicy;
import com.openmason.engine.ui.data.HostContract;
import com.openmason.engine.ui.data.UiHost;
import com.openmason.engine.ui.graph.CompiledGraph;
import com.openmason.engine.ui.graph.DocumentEnvironment;
import com.openmason.engine.ui.graph.GraphBuilder;
import com.openmason.engine.ui.graph.GraphCompiler;
import com.openmason.engine.ui.graph.GraphDiagnostic;
import com.openmason.engine.ui.runtime.NativeUi;
import com.openmason.engine.ui.runtime.UiCanvasCommands;
import com.openmason.engine.ui.runtime.UiDocs;
import com.openmason.engine.ui.runtime.UiDocumentInstance;
import com.openmason.engine.ui.runtime.UiDocumentSource;
import com.openmason.engine.ui.runtime.UiElement;
import com.openmason.engine.ui.runtime.UiMetrics;
import com.openmason.engine.ui.runtime.UiPreferences;
import com.openmason.engine.ui.runtime.UiRect;
import com.openmason.engine.ui.runtime.UiRuntimeContext;
import com.openmason.engine.ui.runtime.input.DragEvent;
import com.openmason.engine.ui.runtime.input.EventCallbacks;
import com.openmason.engine.ui.runtime.input.UiEventHandler;
import com.openmason.engine.ui.runtime.input.UiEventType;
import com.openmason.engine.ui.runtime.input.UiInputRouter;
import com.openmason.engine.ui.runtime.paint.UiDocumentView;
import com.openmason.engine.ui.runtime.paint.UiPaintHost;
import com.openmason.engine.ui.runtime.paint.UiPainter;
import com.openmason.engine.ui.runtime.widget.PropertyDescriptor;

import java.lang.foreign.Arena;
import java.lang.foreign.ValueLayout;
import java.lang.reflect.Field;
import java.lang.reflect.Method;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Comparator;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.Objects;
import java.util.Random;
import java.util.TreeMap;
import java.util.TreeSet;
import java.util.concurrent.CompletableFuture;

import static com.openmason.engine.ui.runtime.UiDocs.box;
import static com.openmason.engine.ui.runtime.UiDocs.component;
import static com.openmason.engine.ui.runtime.UiDocs.inst;
import static com.openmason.engine.ui.runtime.UiDocs.label;
import static com.openmason.engine.ui.runtime.UiDocs.node;
import static com.openmason.engine.ui.runtime.UiDocs.rule;
import static com.openmason.engine.ui.runtime.UiDocs.screen;

/**
 * What the Java script runtime did, for tests/ui_script_test.cpp: documents with random scripts, random things that
 * happen to them, and everything a host can see after each. In the runtime's package for its test samples.
 *
 * It needs the Java UI runtime, which is gone: check out commit 79c8ae74, the last one that has it, and compile this
 * file there against engine-core and engine-ui (target/classes and target/test-classes) and their dependencies. Then
 *
 *   java --enable-native-access=ALL-UNNAMED -cp ... com.openmason.engine.ui.script.ScriptTraceGen <out.bin> <steps> <seed | first-last>...
 *
 * trace.bin has 20 steps of the seeds
 *   26 32 117 144 341 387 390 405 448 477 522 634
 *   656 661 697 700 743 754 770 794 819 837 870 893,
 * chosen so that everything 900 seeds came across is in it: operations, events, findings, kinds of document.
 *
 * Scripts avoid what that runtime left to hash order or chance: lists of classes are sorted, metrics never iterated.
 */
final class ScriptTraceGen {

    private static final HostContract SESSION = HostContract.of("t:session", 1);
    private static final HostContract SETTINGS = HostContract.of("t:settings", 1);
    private static final HostContract INV = HostContract.of("t:inv", 1);
    private static final HostContract NET = HostContract.of("t:net", 1);
    private static final HostContract SECRET = HostContract.of("t:secret", 1);
    private static final DataType.Obj PARAMS = DataType.object("mode", DataType.string().orNull(), "with", DataType.ANY, "n", DataType.integer().orNull(), "f", DataType.ANY);
    private static final List<String> STATES = List.of("hover", "active", "focus", "focus-visible", "checked", "invalid",
        "disabled", "hot");

    // ── values ──────────────────────────────────────────────────────────────

    private static UiValue v(Object o) {
        return switch (o) {
            case null -> UiValue.NULL;
            case List<?> l -> new UiValue.Arr(l.stream().map(ScriptTraceGen::v).toList());
            case Map<?, ?> m -> {
                Map<String, UiValue> out = new LinkedHashMap<>();
                m.forEach((k, x) -> out.put((String) k, v(x)));
                yield new UiValue.Obj(out);
            }
            default -> UiDocs.value(o);
        };
    }

    private static UiValue arr(Object... items) {
        return v(Arrays.asList(items));
    }

    private static Map<String, Object> map(Object... kv) {
        Map<String, Object> m = new LinkedHashMap<>();
        for (int i = 0; i < kv.length; i += 2) {
            m.put((String) kv[i], kv[i + 1]);
        }
        return m;
    }

    // ── scripts ─────────────────────────────────────────────────────────────

    private static final String LIB = """
        local function show(v, d)
          local t = type(v)
          if t == "table" then
            local mt = getmetatable(v)
            if mt == "ui.Element" then return tostring(v) end
            if mt == "ui.Handle" then return "handle<" .. v.kind .. "," .. tostring(v.status) .. "," .. tostring(v.value) .. ">" end
            if mt == "ui.Canvas" then return "canvas" end
            if (d or 0) > 5 then return "..." end
            local ks = {}
            for k, x in pairs(v) do ks[#ks + 1] = tostring(k) .. "=" .. show(x, (d or 0) + 1) end
            table.sort(ks)
            return "{" .. table.concat(ks, ",") .. "}"
          elseif t == "function" or t == "thread" or t == "userdata" then return "<" .. t .. ">"
          end
          return tostring(v)
        end
        local PAIR = setmetatable({ 1, 2 }, { __tostring = function() return "a pair" end })
        local function at(id) return ui.get(id) or ui.root end
        local function order(v) local ks = {} for k in pairs(v) do ks[#ks + 1] = tostring(k) end return table.concat(ks, " ") end
        local function sorted(t) table.sort(t) return t end
        local function try(what, f, ...)
          local r = table.pack(pcall(f, ...))
          for i = 1, r.n do r[i] = show(r[i]) end
          ui.log(what, table.unpack(r, 1, r.n))
          return r
        end
        """;

    /** Statements; $x is replaced by a random x. Each may also run unprotected, and then fail its whole call. */
    private static final String[] STATEMENTS = {
        "$E:setText($V)", "$E:setText('t' .. n)", "$E:set($P, $V)", "$E:clear($P)", "return $E:prop($P)", "return $E:text()",
        "return sorted($E:classes())", "return $E:hasClass($C)", "$E:addClass($C)", "$E:removeClass($C)", "$E:toggleClass($C)",
        "$E:toggleClass($C, $B)", "$E:style($Y, $V)", "$E:style('opacity', 0.5)", "$E:style('width', $N)", "$E:clearStyle($Y)",
        "return $E:computed($Y)", "return $E:hasState($T)", "$E:setState($T, $B)", "$E:setState($T)", "return $E:enabled()",
        "$E:setEnabled($B)", "return $E:focus()", "return ui.focus($E)", "$E:scrollTo($N, $N)", "return $E:rect()",
        "return $E:parent()", "return $E:children()", "return $E:q($S)", "return $E:qAll($S)", "return $E:name(), $E:type(), $E:id()",
        "return $E:exists()", "return ui.q($S)", "return ui.qAll($S)", "return ui.get($K)", "return ui.param($Q)", "return ui.params()",
        "return order(ui.params() or {})", "return ui.document, ui.key, ui.api, ui.root", "return ui.read($D)", "return ui.read($D)",
        "W[#W + 1] = ui.watch($D, function(v, s) ui.log('watch', show(v), s) $s end)", "local w = $W if w then w.cancel() end",
        "H[#H + 1] = ui.action($A, $R)", "H[#H + 1] = ui.action($A, $R)", "ui.request($A, $R)", "H[#H + 1] = ui.sleep($N / 100)",
        "local h = $H if h then h:cancel() end", "local h = $H return h and h:done()",
        "H[#H + 1] = ui.tween($E, { [$Y] = $V }, $N / 100, $G, $O)", "H[#H + 1] = ui.tween($E, { opacity = $N / 100, ['translate-x'] = $N }, 0.2, $G)",
        "H[#H + 1] = ui.tween($E, { opacity = 0.3 }, 0.1)", "H[#H + 1] = ui.tween($E, { width = $N, height = $N }, $N / 200, 'ease-in')",
        "H[#H + 1] = ui.play($L, $M)", "H[#H + 1] = ui.play('pulse', { on_event = function(e) ui.log('clip', e) $s end })",
        "return ui.stop($H or $L, $U)", "return ui.stop($L)", "return ui.seek($H or $L, $N / 100)", "return ui.speed($H or $L, $N / 50)",
        "ui.release($E, $Y)", "H[#H + 1] = ui.setState($Z, $J)", "return ui.machineState($Z)", "return ui.clock('ui'), ui.clock('game')",
        "return ui.clock($S)", "local m = ui.metrics() return m.width, m.height, m.uiScale, m.pixelRatio, m.scale", "ui.sound($I, { volume = $N / 100 })",
        "ui.navigate($I, $R)", "return ui.time()", "ui.warn('warned', $V, nil, $N)", "ui.log('ä€😀', ('ä€'):sub(1, $N % 5))", "ui.log(('\\xF0\\x90\\x28\\xE0\\x80\\x80\\xF4\\x9F'):sub(1, 1 + $N % 7))",
        "I[#I + 1] = $E:on($X, function(ev) ui.log('late', ev.type) $s end)", "local i = $a[1] if i then $E:off($X, i) end", "$E:off($X, F)", "$E:on($X, F)",
        "ui.on($K, function(x) ui.log('custom', show(x)) $s end)", "ui.raise($K, { n = n })", "ui.raise($K)", "ui.emit('changed', { value = n })", "ui.emit($I, $R)",
        "ui.async(function() ui.log('async') ui.await(ui.sleep($N / 100)) ui.log('awake') $s end)", "ui.async(function() error('in async ' .. n) end)",
        "ui.async(function() local h = $H if h then ui.log('waited', show((ui.await(h)))) end end)", "ui.await(ui.sleep(0.05)) ui.log('slept')",
        "local r, e = ui.await(ui.action($A, $R)) ui.log('got', show(r), tostring(e))", "local h = $H if h then ui.log('h', show((ui.await(h)))) end",
        "coroutine.yield(1)", "error('boom ' .. n)", "error(setmetatable({}, { __tostring = function() return 'an object' end }))", "error('main.lua:7: forged')", "error()", "local x = nil; x.y = 1", "return $E:nope()", "nothing()",
        "return ui.q($V)", "return pcall(ui.await, 5)", "$E:set('text', { n = 1 })", "$E:style('width', 0 / 0)", "$E:scrollTo(1 / 0, $N)", "ui.request('t:net.now', { mode = 'now', with = { 1, nil, 3 } })",
        "ui.request('t:net.any', { mode = 'now', f = print })", "local t = {} t.t = t ui.request('t:net.any', t)", "return require($m)", "return require('util').twice(n)", "ui.close()",
        "local c = CV[1] or $E:canvas() CV[1] = c c:rect(n, 2, 3.5, 4, 0xff00aa, 0.5) c:text('s' .. n % 3, 1, 2) c:sprite('t:tex/a', 0, 0, 8, 8) c:number(n, 1, 1) return c:used(), c:size()",
        "if CV[1] then CV[1]:clear():line(0, 0, n, n) CV[1]:clip(0, 0, 5, 5) CV[1]:unclip() CV[1]:circle(1, 2, 3) end", "g = (g or 0) + 1 return g",
        "local g <close> = setmetatable({}, { __close = function() ui.log('closed') end }) ui.await(ui.sleep(0.3)) ui.log('not closed')",
        "ui.converter('late', { result = 'string', to = function(v) return tostring(v) end })", "ui.converter($S, { result = $V, to = print })", "return string.format('%5.2f|%q', $N / 7, $V == nil)",
        "return $N // 3, $N / 2, $N * 1.0, 2^53, -0.0, 1e15, 1e100, 7 // 0.0", "for i = 1, 300 do ui.raise('loop', i) end", "ui.on('again', function() ui.raise('again') end) ui.raise('again')",
        "setmetatable({}, { __gc = print })", "local s = ('x'):rep(1e8) return #s", "return #string.rep('ab', 40)", "return ui.setState($Z, 'open'), ui.setState($Z, 'closed')", "return tostring($E), $E == $E, $E.key", "return getmetatable($E), getmetatable('x')",
    };

    private static final Map<Character, String[]> CHOICES = Map.ofEntries(
        Map.entry('E', new String[]{"at('go')", "at('out')", "at('other')", "at('panel')", "at('field')", "at('a')", "at('b')", "at('plus')", "at('value')", "at('frame')", "at('title')",
            "at('scroll')", "at('list')", "at('cv')", "at('bound')", "at('out')", "at('panel')", "at('value')", "ui.root", "ui.q('#title')", "ui.q('.hot')", "ui.q('Canvas')", "ui.get('go')",
            "(els[1 + n % #els])"}),
        Map.entry('V', new String[]{"1", "2.5", "'red'", "'#FF8800'", "'#ff8800cc'", "nil", "true", "''", "'50%'", "'auto'", "'flex'", "'none'", "40", "'ui'", "PAIR", "'12dpx'", "'var(--accent)'", "'bold'"}),
        Map.entry('P', new String[]{"'text'", "'text'", "'focusable'", "'nope'", "'tooltip'", "'enabled'", "'itemHeight'", "'capacity'", "'maxLength'", "'horizontal'"}),
        Map.entry('C', new String[]{"'hot'", "'cold'", "'big'", "'x'", "'bound'"}),
        Map.entry('B', new String[]{"true", "false", "nil", "n % 2 == 0"}),
        Map.entry('Y', new String[]{"'opacity'", "'width'", "'height'", "'color'", "'translate-y'", "'display'", "'--accent'", "'nope'", "'background-color'", "'scale'"}),
        Map.entry('N', new String[]{"0", "1", "7", "12", "33", "50", "100", "-5", "2.25", "n"}),
        Map.entry('T', new String[]{"'hot'", "'disabled'", "'checked'", "'weird'", "'hover'", "'invalid'"}),
        Map.entry('S', new String[]{"'#go'", "'.hot'", "'Button'", "'#panel > Label'", "'Box Label:hot'", "'##'", "''", "'Label, Button'", "'#nope'", "'.a:hover'", "'Box >'"}),
        Map.entry('K', new String[]{"'panel'", "'a/plus'", "'nope'", "''", "'plus'", "'value'", "'ping'"}),
        Map.entry('Q', new String[]{"'title'", "'size'", "'nope'", "nil"}),
        Map.entry('D', new String[]{"'session.online'", "'session.count'", "'session'", "'session.list[1]'", "'secret.x'", "'nobody'", "'.rel'", "'a..b'", "'inv'", "'settings.volume'", "'session.nope'"}),
        Map.entry('A', new String[]{"'t:net.ping'", "'t:net.par'", "'t:net.sup'", "'t:net.now'", "'t:net.any'", "'t:net.nope'", "'t:secret.act'", "'t:net.par'"}),
        Map.entry('R', new String[]{"nil", "{}", "{ mode = 'now', with = n }", "{ mode = 'fail' }", "{ mode = 'throw' }", "{ mode = 'later' }", "{ mode = 'set', n = n }", "{ mode = 'now', with = { a = 1, b = { true } } }",
            "{ mode = 3 }", "{ 1, 2 }", "'x'", "{ mode = 'fill', n = n % 9 }", "{ mode = 'close' }", "{ mode = 'reload' }", "{ mode = 'epoch' }"}),
        Map.entry('G', new String[]{"'linear'", "'ease-out'", "'cubic-bezier(0.1, 0.7, 1.0, 0.1)'", "'cubic-bezier(2,0,1,1)'", "'Cubic-Bezier( .5,-11, 1., 1e0 ,)'", "'bounce'", "nil", "'step'", "'cubic-bezier(1,2,3)'"}),
        Map.entry('O', new String[]{"nil", "{ delay = 0.05 }", "{ fill = 'release' }", "{ fill = 'x' }", "{ composite = 'add' }", "{ clock = 'game' }", "{ clock = 'moon' }", "{ from = { opacity = 0.9 } }", "7", "{ composite = 1, delay = 'x' }"}),
        Map.entry('L', new String[]{"'pulse'", "'spin'", "'nope'"}),
        Map.entry('M', new String[]{"nil", "{ loop = 'loop' }", "{ loop = 'ping-pong', speed = 2 }", "{ loop = 'x' }", "{ loop = false, blend = 0.1 }", "{ restart = false }", "{ at = 0.3 }", "{ speed = -1 }", "{ reduced = 'spin', loop = true }",
            "{ composite = 'add', fill = 'release' }"}),
        Map.entry('U', new String[]{"nil", "'hold'", "'end'", "'release'", "'x'"}),
        Map.entry('Z', new String[]{"'door'", "'nope'"}),
        Map.entry('J', new String[]{"'open'", "'closed'", "'nope'"}),
        Map.entry('I', new String[]{"'changed'", "'t:sounds/click'", "'elsewhere'", "'nowhere'"}),
        Map.entry('X', new String[]{"'click'", "'pointer-down'", "'POINTER_UP'", "'key-down'", "'focus-in'", "'changed'", "'nope'", "'pointer-enter'", "'change'", "'wheel'"}),
        Map.entry('H', new String[]{"H[1 + n % 5]", "H[#H]", "H[#H - 1]"}),
        Map.entry('W', new String[]{"W[1 + n % 3]", "W[#W]"}),
        Map.entry('a', new String[]{"I"}),
        Map.entry('m', new String[]{"'util'", "'t:lib/shared'", "'t:lib/gone'", "'t:lib/undeclared'", "'missing'", "'bad'", "'cycle'", "3"}));

    private static final String[] EVENTS = {"click", "pointer-down", "pointer-up", "pointer-enter", "pointer-leave", "pointer-move", "key-down",
        "key-up", "text-input", "change", "commit", "focus-in", "focus-out", "focus", "blur", "wheel", "navigate", "submit", "cancel", "drag-over",
        "drag-drop", "drag-enter", "drag-leave", "drag-end", "dismiss", "composition", "pointer-cancel"};

    private final Random random;

    private ScriptTraceGen(long seed) {
        random = new Random(seed);
    }

    private String pick(String... of) {
        return of[random.nextInt(of.length)];
    }

    private String statement(int depth) {
        StringBuilder out = new StringBuilder();
        String s = pick(STATEMENTS);
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            if (c != '$') {
                out.append(c);
            } else {
                char what = s.charAt(++i);
                out.append(what == 's' ? (depth > 1 ? "" : body(1, depth + 1)) : pick(CHOICES.get(what)));
            }
        }
        return out.toString();
    }

    private String body(int most, int depth) {
        StringBuilder out = new StringBuilder();
        for (int i = random.nextInt(most) + 1; i > 0; i--) {
            String s = statement(depth);
            boolean raw = random.nextInt(4) == 0;
            // What waits cannot be protected and logged by one helper alike: it is, a coroutine may yield through pcall.
            out.append(raw && !s.startsWith("return") ? "do " + s + " end\n" : "try('s" + random.nextInt(100) + "', function() " + s + " end)\n");
        }
        return out.toString();
    }

    private String script(boolean component, List<String> keys) {
        StringBuilder s = new StringBuilder(LIB);
        s.append("local n, H, W, I, CV = 0, {}, {}, {}, {}\nlocal els = {}\nlocal function F(ev) ui.log('F', ev.type) end\n");
        s.append("runs = (runs or 0) + 1\nui.log('top', runs, ui.key)\n");
        if (random.nextInt(4) == 0) {
            s.append("els[1] = ui.root\n").append(body(2, 1));
        }
        if (random.nextInt(25) == 0) {
            s.append(pick("local x = = 1\n", "error('at load')\n", "while true do local q = {} end\n".substring(0, 0), "end\n"));
        }
        s.append("ui.converter('lua_show', { result = '").append(pick("string", "string?", "any", "int")).append("', to = function(v) ")
            .append(random.nextInt(5) == 0 ? "ui.q('#out'):setText('impure') " : "").append(random.nextInt(4) == 0 ? "if v == 3 then error('no threes') end " : "")
            .append(random.nextInt(6) == 0 ? "if v == 2 then return 0 / 0 end " : "").append(random.nextInt(6) == 0 ? "ui.log('conv', show(ui.read('session.count'))) " : "")
            .append("return ").append(pick("'v' .. tostring(v)", "v", "tostring(v)", "nil")).append(" end")
            .append(random.nextBoolean() ? ", back = function(v) if v == 'bad' then error('cannot') end return tonumber(v) or #tostring(v) end" : "").append(" })\n");
        s.append("function plain(v) return v and 'flex' or 'none' end\n");
        boolean table = random.nextBoolean();
        s.append(table ? "local M = {}\n" : "");
        String m = table ? "M." : "";
        s.append("function ").append(m).append("on_open(ui)\n  ui.log('open', ui.root.key)\n  els = { ui.root, ui.root:children()[1] or ui.root, ui.get('").append(keys.getFirst()).append("') or ui.root }\n");
        for (int i = 4 + random.nextInt(8); i > 0; i--) {
            String key = keys.get(random.nextInt(keys.size()));
            String event = !component && random.nextInt(10) == 0 ? "changed" : EVENTS[random.nextBoolean() ? random.nextInt(EVENTS.length) : random.nextInt(7)];
            s.append("  do local e = ui.get('").append(key).append("') if e then I[#I + 1] = try('on', e.on, e, '").append(event).append("', function(ev)\n    n = n + 1\n");
            if (random.nextInt(2) == 0) {
                s.append("    ui.log('ev ").append(key).append("', show(ev), order(ev))\n");
            }
            s.append(body(3, 0));
            if (random.nextInt(5) == 0) {
                s.append("    if ev.stop then ev:").append(pick("stop", "stopImmediate", "prevent", "accept", "accept")).append("() end\n");
            }
            s.append("  end").append(random.nextInt(4) == 0 ? ", 'trickle'" : "").append(") end end\n");
        }
        s.append(body(4, 0)).append("end\n");
        if (random.nextInt(3) > 0) {
            s.append("function ").append(m).append("update(dt)\n  n = n + 1\n  if n % ").append(5 + random.nextInt(9)).append(" == 3 then\n").append(body(2, 0)).append("  end\nend\n");
        }
        if (random.nextInt(4) == 0) {
            s.append("function ").append(m).append("on_input(ev)\n  ui.log('input', show(ev))\n").append(random.nextInt(3) == 0 ? body(1, 0) : "")
                .append("  return ev.key == 32").append(random.nextInt(4) == 0 ? " or ev:stop()" : "").append("\nend\n");
        }
        if (random.nextInt(2) == 0) {
            s.append("function ").append(m).append("on_close(ui)\n  ui.log('bye', runs)\n").append(body(2, 0)).append("end\n");
        }
        if (random.nextInt(4) == 0) {
            s.append("function ").append(m).append("on_reload(ui)\n  ui.log('again')\n").append(body(2, 0)).append("end\n");
        }
        s.append("---@param x any\n---@return string text\nfunction ").append(m).append("helper(x) return 'helped ' .. tostring(x) .. ").append(random.nextInt(4) == 0 ? "nil" : "'.'").append(" end\n");
        s.append(table ? "return M\n" : "");
        return s.toString();
    }

    // ── documents ───────────────────────────────────────────────────────────

    private static UiDocs.N button(String id) {
        return node(id, "Button").name(id).style("width", 60).style("height", 20).prop("focusable", true);
    }

    private static final UiStyleSheet SHEET = UiDocs.sheet("main", Map.of("--accent", "#336699"), List.of("hot"),
        rule(".hot", "opacity", 0.8, "color", "#FF0000"), rule(".big", "height", 40), rule("Button:hover", "opacity", 0.9), rule("Label:hot", "color", "#00FF00"));

    private static OmuiArchive animated(OmuiArchive doc, String target) {
        UiAnimationClip pulse = new UiAnimationClip("pulse", 0.4, UiAnimationClip.LoopMode.ONCE, List.of(track(target, "style:opacity", 1, 0.2)),
            List.of(new UiAnimationClip.AnimEvent(0.1, "first", Map.of()), new UiAnimationClip.AnimEvent(0.3, "second", Map.of())), Map.of());
        UiAnimationClip spin = new UiAnimationClip("spin", 0.25, UiAnimationClip.LoopMode.LOOP, List.of(track(target, "style:rotate", 0, 90)),
            List.of(new UiAnimationClip.AnimEvent(0.2, "turn", Map.of())), Map.of());
        UiValue machine = v(map("id", "door", "initial", "closed", "states", List.of(map("name", "closed"), map("name", "open", "clip", "pulse")),
            "transitions", List.of(map("from", "open", "to", "closed", "clip", "pulse", "blend", 0.05))));
        return doc.withAnimation(pulse).withAnimation(spin).withStateMachine(StateMachineCodec.read("door", "door", machine, new UiDiagnostics()));
    }

    private static UiAnimationClip.AnimTrack track(String target, String property, double from, double to) {
        return new UiAnimationClip.AnimTrack(target, property, List.of(
            new UiAnimationClip.AnimKey(0, UiValue.of(from), com.openmason.engine.format.omui.UiEasing.LINEAR, Map.of()),
            new UiAnimationClip.AnimKey(0.25, UiValue.of(to), com.openmason.engine.format.omui.UiEasing.EASE_OUT, Map.of())), Map.of());
    }

    private static final byte[] SHARED = "return { twice = function(x) return x * 2 end, who = ui.key }".getBytes(StandardCharsets.UTF_8);

    private static OmuiArchive code(OmuiArchive doc, String part, String source) {
        List<UiDependency> deps = new ArrayList<>();
        for (String id : List.of("t:lib/shared", "t:lib/gone")) {
            deps.add(UiDependency.shared(id, UiDependency.Kind.SCRIPT, UiBytes.copyOf(SHARED).sha256(), SHARED.length, "UI/" + id.replace(':', '/') + ".lua"));
        }
        return ScriptRig.withCode(doc, part, source).withScript("util", "local M = {} function M.twice(x) return x * 2 end return M")
            .withScript("bad", "return = 1").withScript("cycle", "return require('cycle')").withDependencies(new OmuiArchive.UiDependencies(deps, Map.of()));
    }

    private OmuiArchive counter(boolean graph) {
        UiDocument.ComponentDef def = new UiDocument.ComponentDef(List.of(UiDocs.param("title", ValueType.STRING, "Counter"), UiDocs.param("size", ValueType.INT, 3)),
            List.of(new UiDocument.EventDef("changed", List.of(new UiDocument.Param("value", ValueType.INT)), Map.of())), List.of(), Map.of());
        OmuiArchive doc = component("t:ui/counter", box("frame").style("flex-direction", "row").kids(button("plus"), label("value", "0").name("value").cls("hot"),
            label("title", "").name("title").bind("prop:text", ".title")), def, SHEET);
        doc = animated(doc, "frame");
        if (graph) {
            doc = doc.withGraph(count());
        }
        return random.nextInt(8) == 0 ? doc : code(doc, "counter", script(true, List.of("plus", "value", "frame", "title")));
    }

    private OmuiArchive card() {
        return code(component("t:ui/card", box("frame").style("height", 18).kids(label("title", "card")), new UiDocument.ComponentDef(List.of(), List.of(), List.of(), Map.of())),
            "card", script(true, List.of("title", "frame", "title")));
    }

    private static UiGraph count() {
        return new GraphBuilder("count").var("n", ValueType.INT, 0).node("click", "ui:event.click", "target", "plus")
            .node("inc", "ui:variable.increment", "variable", "n").node("get", "ui:variable.get", "variable", "n")
            .node("show", "ui:element.set-text", "target", "value").link("click.then", "inc.exec").link("inc.then", "show.exec").link("get.value", "show.text").build();
    }

    private UiGraph bridge(boolean broken) {
        GraphBuilder g = new GraphBuilder("bridge")
            .node("on_ping", "ui:event.custom", "name", "ping", "params", GraphBuilder.params("n", "int"))
            .node("call", "lua:call", "function", "helper").node("show", "ui:element.set-text", "target", broken ? "missing" : "out")
            .node("answer", "ui:event.raise", "name", "panel", "params", GraphBuilder.params("n", "int"))
            .link("on_ping.then", "call.exec").link("on_ping.n", "call.x").link("call.then", "show.exec").link("call.text", "show.text").link("show.then", "answer.exec").link("on_ping.n", "answer.n")
            .node("go", "ui:event.click", "target", "go").node("ask", "ui:action.invoke", "action", "t:net.par")
            .node("fmt", "ui:format", "template", "asked {n}").node("tell", "ui:element.set-text", "target", "out")
            .link("go.then", "ask.exec").link("ask.then", "tell.exec").link("ask.result", "fmt.n").link("fmt.text", "tell.text")
            .node("opened", "ui:event.open").node("fade", "ui:anim.tween", "target", "panel", "property", random.nextInt(4) == 0 ? "nonsense" : "opacity", "=value", 0.4, "=duration", 0.2)
            .link("opened.then", "fade.exec");
        return g.build();
    }

    private OmuiArchive screenDoc(int variant) {
        List<UiDocs.N> kids = new ArrayList<>(List.of(button("go"), button("other").cls("hot").prop("draggable", true), label("out", "idle").name("out"),
            box("panel").name("panel").style("width", 80).style("height", 24).kids(label("title", "ä title").name("title")),
            node("field", "TextField").name("field").style("width", 80).style("height", 20).bind("prop:text", "settings.volume", UiNode.BindingMode.TWO_WAY, "lua_show"),
            label("bound", "").name("bound").bind("prop:text", "session.count", UiNode.BindingMode.TO_TARGET, "lua_show").bind("style:display", "session.online", UiNode.BindingMode.TO_TARGET, "plain")
                .bind("class:bound", "session.online"),
            node("scroll", "ScrollView").name("scroll").style("height", 30).kids(box("tall").style("height", 90).kids(label("deep", "deep"))),
            inst("a", "t:ui/counter", Map.of("title", "A"))));
        if (variant != 1) {
            kids.add(inst("b", "t:ui/counter", Map.of("size", 9)));
        }
        if (variant != 2) {
            kids.add(node("cv", "Canvas").name("cv").style("width", 40).style("height", 20).prop("capacity", random.nextInt(5) == 0 ? 10 : 512));
        }
        kids.add(node("list", "ListView").style("height", 40).style("flex-shrink", 0).prop("itemHeight", random.nextBoolean() ? 20 : 0).bind("prop:items", "inv")
            .kids(box("row").style("height", 20).kids(inst("card", "t:ui/card", Map.of()), label("name", "?").bind("prop:text", ".name"))));
        if (random.nextInt(3) == 0) {
            java.util.Collections.shuffle(kids, random);
        }
        OmuiArchive doc = UiDocs.declare(screen("t:ui/main", box("root").style("width", 300).style("height", 400).kids(kids.toArray(UiDocs.N[]::new)), SHEET),
            List.of(), "t:session@1", "t:settings@1", "t:inv@1", "t:net@1");
        doc = animated(doc, "panel");
        if (random.nextInt(3) == 0) {
            doc = doc.withGraph(bridge(random.nextInt(3) == 0));
        }
        if (random.nextInt(60) == 0) {
            UiManifest m = doc.manifest();
            doc = doc.withManifest(new UiManifest(m.schemaVersion(), m.documentId(), m.kind(), m.displayName(), 2, m.layoutSemantics(), m.requires(), m.hostApis(), m.providers(), m.unknown()));
        }
        String part = random.nextInt(20) == 0 ? "other_main" : "main";
        if (random.nextInt(12) == 0) {
            return doc;
        }
        doc = code(doc, part, script(false, List.of("go", "other", "field", "a", "b", "panel", "scroll", "title", "root", "a/plus")));
        if (random.nextInt(20) == 0) {
            UiDocument d = doc.document();
            doc = doc.withDocument(new UiDocument(d.root(), d.styleSheets(), pick("t:lib/shared", "t:lib/gone", "gone"), d.component(), d.unknown()));
        }
        return doc;
    }

    // ── one document at work ────────────────────────────────────────────────

    private static final class World {
        final List<OmuiArchive> docs;
        final UiHost host = new UiHost();
        final DataCell session = new DataCell(DataType.object("online", DataType.bool(), "count", DataType.integer(), "list", DataType.list(DataType.ANY, null)), v(map("online", false, "count", 1, "list", List.of("x", "y"))));
        final DataCell settings = new DataCell(DataType.object("volume", DataType.ANY), v(map("volume", 5)));
        final DataCollection inv = new DataCollection(DataType.list(DataType.object("id", DataType.string(), "name", DataType.string()), "id"));
        final List<UiValue> log = new ArrayList<>();
        final List<CompletableFuture<UiValue>> held = new ArrayList<>();
        final UiDocumentInstance ui;
        final UiDocumentView view;
        UiScriptRuntime rt;
        final UiEventHandler grab = e -> ((DragEvent) e).setPayload(v(map("item", 7, "from", "other")));
        final UiEventHandler dragged = e -> log.add(arr("dragged", ((DragEvent) e).session().outcome().ordinal()));
        int consoleSeen;
        int reloads;
        float width = 300;
        float height = 400;
        float scale = 1;

        World(List<OmuiArchive> docs, UiDocumentSource source, UiScriptOptions options) {
            this.docs = docs;
            host.data().register("session", session, SESSION);
            host.data().registerEditable("settings", settings, SETTINGS, new EditPolicy("t:settings.apply", null));
            host.data().register("inv", inv, INV);
            host.data().register("secret", new DataCell(DataType.ANY, UiValue.of(1)), SECRET);
            fill(3);
            action("t:net.ping", NET, ActionSpec.Reentrancy.REJECT_WHILE_PENDING, false);
            action("t:net.par", NET, ActionSpec.Reentrancy.PARALLEL, true);
            action("t:net.sup", NET, ActionSpec.Reentrancy.CANCEL_PREVIOUS, true);
            action("t:net.now", NET, ActionSpec.Reentrancy.PARALLEL, false);
            action("t:net.any", NET, ActionSpec.Reentrancy.PARALLEL, false);
            action("stonebreak:network.resync", NET, ActionSpec.Reentrancy.PARALLEL, false);
            action("stonebreak:screen.pause.resume", NET, ActionSpec.Reentrancy.PARALLEL, false);
            action("stonebreak:screen.pause.quit", NET, ActionSpec.Reentrancy.PARALLEL, false);
            action("t:secret.act", SECRET, ActionSpec.Reentrancy.PARALLEL, false);
            ui = UiDocumentInstance.instantiate(docs.getFirst(), UiRuntimeContext.basic().withMeasurer(UiDocs.FIXED_TEXT).withSource(source));
            ui.setMetrics(UiMetrics.of(300, 400, 1));
            ui.update();
            view = new UiDocumentView(ui, new UiPainter(UiPaintHost.NONE, null));
            if (ui.find("other") != null) {
                ui.find("other").on(UiEventType.DRAG_START, grab);
                ui.find("other").on(UiEventType.DRAG_END, dragged);
            }
            rt = UiScripts.open(view, host, null, options, new UiScriptServices() {
                @Override
                public void playSound(String id, UiValue.Obj o) {
                    log.add(arr("sound", id, o));
                }

                @Override
                public boolean navigate(String target, UiValue.Obj args) {
                    log.add(arr("navigate", target, args));
                    return !"nowhere".equals(target);
                }

                @Override
                public void requestClose() {
                    log.add(arr("close"));
                }
            });
            layout();
        }

        void action(String id, HostContract contract, ActionSpec.Reentrancy reentrancy, boolean cancellable) {
            ActionHandler handler = (args, ctx) -> {
                int n = held.size();
                CompletableFuture<UiValue> f = new CompletableFuture<>();
                held.add(f);
                log.add(arr("start", n, id, args, ctx.site().elementKey(), ctx.site().origin().name().toLowerCase(), ctx.generation()));
                ctx.onCancel(() -> log.add(arr("cancelled", n)));
                UiValue with = args.get("with") == null ? UiValue.NULL : args.get("with");
                int count = args.get("n") instanceof UiValue.Num x ? (int) x.value() : 0;
                switch (args.get("mode") instanceof UiValue.Str s ? s.value() : "later") {
                    case "now" -> f.complete(with);
                    case "fail" -> f.completeExceptionally(new IllegalArgumentException("refused"));
                    case "throw" -> {
                        f.complete(UiValue.NULL);
                        throw new IllegalStateException("thrown");
                    }
                    case "set" -> {
                        session.set(v(map("online", count % 2 == 0, "count", count, "list", List.of())));
                        f.complete(UiValue.NULL);
                    }
                    case "fill" -> {
                        fill(count);
                        f.complete(UiValue.NULL);
                    }
                    case "close" -> {
                        if (rt != null) {
                            rt.close();
                        }
                        f.complete(UiValue.NULL);
                    }
                    case "reload" -> {
                        if (rt != null && reloads++ < 2) { // an on_open that has its document reloaded never ends
                            rt.reload();
                        }
                        f.complete(UiValue.NULL);
                    }
                    case "epoch" -> {
                        host.advanceEpoch("moved");
                        f.complete(UiValue.NULL);
                    }
                    default -> { }
                }
                return f;
            };
            host.actions().register(ActionSpec.of(id, contract, PARAMS, DataType.ANY).withReentrancy(reentrancy).withCancellable(cancellable), handler);
        }

        void fill(int n) {
            List<UiValue> items = new ArrayList<>();
            for (int i = 0; i < n; i++) {
                items.add(v(map("id", "s" + (i * 7 % 11), "name", "item" + i)));
            }
            inv.setAll(items);
        }

        void layout() {
            view.layout((int) width, (int) height, scale, 1);
        }

        void exec(UiValue.Arr op) {
            reloads = 0;
            try {
                run(text(op, 0), op);
            } catch (RuntimeException e) {
                log.add(arr("threw", String.valueOf(e.getMessage())));
            }
        }

        static String text(UiValue.Arr op, int i) {
            return ((UiValue.Str) op.items().get(i)).value();
        }

        static double num(UiValue.Arr op, int i) {
            return ((UiValue.Num) op.items().get(i)).value();
        }

        static float real(UiValue.Arr op, int i) {
            return (float) num(op, i);
        }

        static int whole(UiValue.Arr op, int i) {
            return (int) num(op, i);
        }

        void run(String name, UiValue.Arr op) {
            UiInputRouter in = view.input();
            Boolean took = null;
            switch (name) {
                case "frame" -> {
                    in.tick(num(op, 1));
                    view.frame(num(op, 1));
                    layout();
                }
                case "layout" -> layout();
                case "metrics" -> {
                    width = whole(op, 1);
                    height = whole(op, 2);
                    scale = real(op, 3);
                    layout();
                }
                case "move" -> took = in.pointerMove(real(op, 1), real(op, 2));
                case "leave" -> in.pointerLeave();
                case "down" -> took = in.pointerDown(real(op, 1), real(op, 2), whole(op, 3), whole(op, 4));
                case "up" -> took = in.pointerUp(real(op, 1), real(op, 2), whole(op, 3), whole(op, 4));
                case "wheel" -> took = in.wheel(real(op, 1), real(op, 2), real(op, 3), real(op, 4), 0);
                case "key" -> took = in.keyDown(whole(op, 1), whole(op, 2), false);
                case "keyup" -> took = in.keyUp(whole(op, 1), whole(op, 2));
                case "text" -> took = in.text(text(op, 1));
                case "pad" -> took = in.gamepadButton(whole(op, 1), op.items().get(2) == UiValue.TRUE);
                case "focus" -> {
                    if (ui.find(text(op, 1)) != null) {
                        in.focus().focus(ui.find(text(op, 1)), com.openmason.engine.ui.runtime.input.InputDevice.PROGRAM);
                    }
                }
                case "session" -> session.set(op.items().get(1));
                case "sessionstate" -> session.setState("loading".equals(text(op, 1)) ? DataState.LOADING : "missing".equals(text(op, 1)) ? DataState.MISSING : DataState.failed("no session"));
                case "settings" -> settings.set(op.items().get(1));
                case "fill" -> fill(whole(op, 1));
                case "complete" -> {
                    if (whole(op, 1) < held.size() && !held.get(whole(op, 1)).isDone()) {
                        if (op.items().get(2) == UiValue.TRUE) {
                            held.get(whole(op, 1)).complete(op.items().get(3));
                        } else {
                            held.get(whole(op, 1)).completeExceptionally(new IllegalStateException("server down"));
                        }
                        host.drain();
                    }
                }
                case "epoch" -> host.advanceEpoch("left");
                case "reload" -> {
                    reload(docs.get(whole(op, 1)));
                    rt.reload();
                    layout();
                }
                case "rescript" -> rt.reload();
                case "reduced" -> ui.setPreferences(new UiPreferences(op.items().get(1) == UiValue.TRUE, 1f));
                case "scroll" -> {
                    UiElement e = ui.find(text(op, 1));
                    if (e != null) {
                        e.scrollTo(0, real(op, 2));
                    }
                }
                case "game" -> ui.clocks().advance("game", num(op, 1));
                case "break" -> rt.graphDebugger().setBreakpoint(text(op, 1), text(op, 2), true);
                case "resume" -> rt.graphDebugger().resumeAll();
                case "closescripts" -> rt.close();
                case "close" -> view.close();
                default -> throw new AssertionError(name);
            }
            if (took != null) {
                log.add(arr("took", took));
            }
        }

        /**
         * The Java instance gave a reloaded element a copy of its predecessor's handlers, which their owners then took
         * off the predecessor only: after each reload on_input ran once more per event, and the binder's old bindings
         * still wrote. Here the copies go; everybody registers again in the reload.
         */
        private void reload(OmuiArchive doc) {
            Map<String, Object> before = new LinkedHashMap<>();
            for (UiElement e : ui.elements()) {
                if (e.callbacks() != null) {
                    before.put(e.key(), field(e.callbacks(), "entries"));
                }
            }
            ui.reload(doc);
            before.forEach((key, entries) -> {
                UiElement now = ui.find(key);
                for (Object e : (List<?>) entries) {
                    if (now != null && field(e, "handler") != grab && field(e, "handler") != dragged) { // the host's own
                        now.off((UiEventType) field(e, "type"), (UiEventHandler) field(e, "handler"), (EventCallbacks.Phase) field(e, "phase"));
                    }
                }
            });
        }

        private static Object field(Object of, String name) {
            try {
                Field f = of.getClass().getDeclaredField(name);
                f.setAccessible(true);
                return f.get(of);
            } catch (ReflectiveOperationException e) {
                throw new AssertionError(e);
            }
        }

        Map<String, UiValue> dump() {
            Map<String, UiValue> out = new TreeMap<>();
            for (UiElement e : ui.elements()) {
                Map<String, Object> props = new TreeMap<>();
                for (PropertyDescriptor p : e.descriptor().properties().values()) {
                    if (!e.prop(p.name()).equals(p.defaultValue())) {
                        props.put(p.name(), e.prop(p.name()));
                    }
                }
                UiRect r = e.rect();
                List<Object> parts = Arrays.asList(props, e.computedStyle().values(), new ArrayList<>(new TreeSet<>(e.classes())),
                    STATES.stream().filter(e::hasState).toList(), List.of(r.x(), r.y(), r.width(), r.height()), List.of(e.scrollX(), e.scrollY()));
                for (int i = 0; i < parts.size(); i++) {
                    if (!(parts.get(i) instanceof java.util.Collection<?> c && c.isEmpty()) && !Map.of().equals(parts.get(i))) {
                        out.put("e" + i + ":" + e.key(), v(parts.get(i)));
                    }
                }
                UiCanvasCommands c = ui.canvas(e.key());
                if (c != null && rt.isScripted()) {
                    List<Object> floats = new ArrayList<>();
                    double sum = 0;
                    for (int i = 0; i < c.size(); i++) {
                        sum += c.get(i);
                        if (i < 60) {
                            floats.add(c.get(i));
                        }
                    }
                    floats.add(c.size());
                    floats.add(sum);
                    List<Object> texts = new ArrayList<>();
                    for (int i = 0; c.string(i) != null; i++) {
                        texts.add(c.string(i));
                    }
                    for (int i = 0; c.texture(i) != null; i++) {
                        texts.add(c.texture(i));
                    }
                    out.put("canvas:" + e.key(), v(List.of(floats, texts)));
                }
            }
            int n = 0; // sorted: two style values that do not fit were reported in hash order
            for (var d : ui.diagnostics().stream().sorted(Comparator.comparing(d -> d.element() + " " + d.message())).toList()) {
                out.put("d" + n++, arr(d.severity().name(), d.code().name(), d.element(), d.message()));
            }
            n = 0;
            for (UiScriptDiagnostic d : rt.diagnostics()) {
                out.put("s" + n++, arr(d.severity().name(), d.code().name(), d.chunk(), d.line(), d.element(), d.message(), d.node()));
            }
            out.put("rt", arr(rt.isScripted(), rt.isClosed(), rt.pendingCount(), rt.time(), rt.calls(), rt.modules(), rt.graphChunks()));
            out.put("scope", ui.isClosed() ? arr() : arr(view.binder().scope().subscriptionCount(), ui.animator().active(), ui.animator().channelCount()));
            GraphDebugger g = rt.graphDebugger();
            if (g != null) {
                Map<String, Object> hits = new TreeMap<>();
                g.hits().forEach((k, h) -> hits.put(k, List.of(h.time(), h.count())));
                out.put("debug", v(Arrays.asList(hits, new TreeMap<>(g.values()), g.trace(), g.paused().stream().map(p -> List.of(p.token(), p.graph(), p.node(), p.context())).toList())));
            }
            return out;
        }

        /** What happened since the last call; cancellations in a row came in hash order. */
        List<UiValue> happened() {
            List<UiValue> out = new ArrayList<>(log);
            log.clear();
            for (int i = 0; i < out.size(); i++) {
                int to = i;
                while (to < out.size() && out.get(to) instanceof UiValue.Arr a && a.items().getFirst().equals(UiValue.of("cancelled"))) {
                    to++;
                }
                if (to > i) {
                    out.subList(i, to).sort(Comparator.comparingDouble(a -> num((UiValue.Arr) a, 1)));
                    i = to;
                }
            }
            List<UiScriptConsole.Entry> entries = rt.console().entries();
            int fresh = Math.min(entries.size(), rt.console().revision() - consoleSeen);
            consoleSeen = rt.console().revision();
            for (UiScriptConsole.Entry e : entries.subList(entries.size() - fresh, entries.size())) {
                out.add(arr("say", e.time(), e.level().name(), e.source(), e.message()));
            }
            return out;
        }
    }

    // ── what happens to it ──────────────────────────────────────────────────

    private final java.util.ArrayDeque<UiValue> planned = new java.util.ArrayDeque<>();

    /** Presses `at`, moves to each of `via` and lets go there. */
    private void plan(UiElement at, UiElement... via) {
        float[] p = inside(at);
        planned.add(arr("down", p[0], p[1], 0, 0));
        for (UiElement e : via) {
            p = inside(e);
            planned.add(arr("move", p[0], p[1]));
        }
        planned.add(arr("up", p[0], p[1], 0, 0));
    }

    private float[] inside(UiElement e) {
        return new float[]{e.rect().x() + e.rect().width() * random.nextFloat(), e.rect().y() + e.rect().height() * random.nextFloat()};
    }

    private UiValue operation(World w) {
        if (!planned.isEmpty()) {
            return planned.poll();
        }
        List<UiElement> all = w.ui.elements().stream().filter(e -> e.rect().width() > 0 && e.rect().height() > 0).toList();
        UiElement at = all.get(random.nextInt(all.size()));
        for (int i = 0; i < 3 && !at.type().equals("Button"); i++) {
            at = all.get(random.nextInt(all.size()));
        }
        if (random.nextInt(4) == 0) {
            plan(at);
            return planned.poll();
        }
        if (random.nextInt(25) == 0 && w.ui.find("other") != null && w.ui.find("other").rect().width() > 0) {
            plan(w.ui.find("other"), all.get(random.nextInt(all.size())), at, all.get(random.nextInt(all.size())));
            return planned.poll();
        }
        List<Integer> running = java.util.stream.IntStream.range(0, w.held.size()).filter(i -> !w.held.get(i).isDone()).boxed().toList();
        float x = at.rect().x() + at.rect().width() * random.nextFloat();
        float y = at.rect().y() + at.rect().height() * random.nextFloat();
        return switch (random.nextInt(40)) {
            case 0, 1, 2, 3, 4, 5, 6, 7 -> arr("frame", pickDt());
            case 8, 9 -> arr("move", x, y);
            case 10, 11, 12, 13, 14 -> arr("down", x, y, random.nextInt(8) == 0 ? 1 : 0, random.nextInt(4) == 0 ? 1 : 0);
            case 15, 16, 17, 18, 19 -> Float.isNaN(w.view.input().pointerX()) ? arr("leave") : arr("up", w.view.input().pointerX(), w.view.input().pointerY(), 0, 0);
            case 20 -> arr("wheel", x, y, 0, random.nextInt(3) - 1);
            case 21, 22 -> arr("key", List.of(257, 258, 32, 65, 256, 262, 264, 259).get(random.nextInt(8)), random.nextInt(4) == 0 ? 1 : 0);
            case 23 -> arr("keyup", List.of(257, 258, 32, 65).get(random.nextInt(4)), 0);
            case 24 -> arr("text", pick("a", "7", "é", "bad", "😀"));
            case 25 -> arr("pad", random.nextInt(15), random.nextBoolean());
            case 26 -> arr("focus", pick("go", "other", "field"));
            case 27, 28 -> arr("session", map("online", random.nextBoolean(), "count", random.nextInt(5), "list", List.of(random.nextInt(3))));
            case 29 -> arr("sessionstate", pick("loading", "missing", "failed"));
            case 30 -> arr("settings", map("volume", random.nextInt(4)));
            case 31 -> arr("fill", random.nextInt(9));
            case 32, 33 -> arr("complete", running.isEmpty() ? 0 : running.get(random.nextInt(running.size())), random.nextInt(4) > 0, pick("done", "ok"));
            case 34 -> arr("scroll", pick("list", "scroll"), random.nextInt(80));
            case 35 -> random.nextInt(3) == 0 ? arr("epoch") : arr("game", 0.1);
            case 36 -> random.nextInt(3) == 0 ? arr("reload", random.nextInt(w.docs.size())) : arr("layout");
            case 37 -> random.nextInt(3) == 0 ? arr("rescript") : arr("leave");
            case 38 -> random.nextInt(3) == 0 ? arr("reduced", random.nextBoolean()) : random.nextInt(3) == 0 ? arr("metrics", 320, 380, List.of(1, 1.5, 2).get(random.nextInt(3))) : arr("frame", 0.3);
            default -> w.rt.graphDebugger() == null ? arr("frame", 0) : random.nextInt(3) == 0 ? arr("break", "bridge", pick("show", "tell", "ask", "fade")) : arr("resume");
        };
    }

    private double pickDt() {
        return List.of(0.016, 0.05, 0.1, 0.25, 0.0, 0.016).get(random.nextInt(6));
    }

    private UiValue play(int steps) {
        OmuiArchive counter = counter(random.nextInt(3) == 0);
        OmuiArchive card = card();
        UiDocumentSource source = UiDocumentSource.of(Map.of("t:ui/counter", counter, "t:ui/card", card), Map.of(),
            Map.of("t:lib/shared", new String(SHARED, StandardCharsets.UTF_8), "t:lib/undeclared", "return {}"));
        List<OmuiArchive> docs = new ArrayList<>(List.of(screenDoc(0), screenDoc(1), screenDoc(2)));
        if (random.nextInt(12) == 0) {
            docs = List.of(ScriptSamples.scriptedPause(), ScriptSamples.graphPause(), ScriptSamples.minigame()).subList(random.nextInt(3), 3).stream()
                .map(d -> UiDocs.declare(d, List.of(), "t:session@1", "t:settings@1", "t:inv@1", "t:net@1")).toList();
        }
        // Large limits: the machine's speed must not show. Small ones only where the count is exact.
        UiScriptOptions options = UiScriptOptions.DEFAULTS.withDeadline(60_000).withGraphDebug(random.nextInt(3) == 0)
            .withInstructionBudget(random.nextInt(10) == 0 ? 3000 + random.nextInt(20000) : 0);
        World w = new World(docs, source, options);
        List<UiValue> out = new ArrayList<>();
        Map<String, UiValue> before = Map.of();
        for (int i = -1; i <= steps; i++) {
            UiValue op = i < 0 ? arr("open") : i == steps ? arr("close") : i == steps - 1 && random.nextInt(4) == 0 ? arr("closescripts") : operation(w);
            if (i >= 0) {
                w.exec((UiValue.Arr) op);
            }
            Map<String, UiValue> now = w.dump();
            Map<String, UiValue> changed = new LinkedHashMap<>();
            for (Map.Entry<String, UiValue> e : now.entrySet()) {
                if (!e.getValue().equals(before.get(e.getKey()))) {
                    changed.put(e.getKey(), e.getValue());
                }
            }
            List<String> gone = before.keySet().stream().filter(k -> !now.containsKey(k)).toList();
            out.add(v(Arrays.asList(op, w.happened(), changed, gone)));
            before = now;
        }
        // Of the revisions only what was opened.
        List<UiValue> opened = new ArrayList<>();
        for (int i = 0; i < docs.size(); i++) {
            UiValue reload = arr("reload", i);
            boolean used = i == 0 || out.stream().anyMatch(s -> ((UiValue.Arr) s).items().getFirst().equals(reload));
            opened.add(used ? document(docs.get(i), source, options.graphDebug()) : UiValue.NULL);
        }
        return v(map("docs", opened,
            "counter", document(counter, source, options.graphDebug()), "card", document(card, source, options.graphDebug()),
            "options", map("debug", options.graphDebug(), "budget", options.instructionBudget()), "steps", out));
    }

    // ── the wire ────────────────────────────────────────────────────────────

    private static UiValue document(OmuiArchive doc, UiDocumentSource source, boolean debug) {
        Map<String, Object> out = new LinkedHashMap<>(((UiValue.Obj) call(NativeUi.class, "document", OmuiArchive.class, doc)).fields());
        out.put("scripts", doc.scripts());
        out.put("scriptDependencies", doc.dependencies().entries().stream().filter(d -> d.kind() == UiDependency.Kind.SCRIPT).map(UiDependency::id).toList());
        out.put("graphs", new ArrayList<>(doc.graphs().keySet()));
        out.put("uiApi", doc.manifest().uiApi());
        List<Object> compiled = new ArrayList<>();
        for (UiGraph g : doc.graphs().values()) {
            CompiledGraph c = GraphCompiler.compile(g, DocumentEnvironment.of(doc, source), debug);
            compiled.add(map("id", g.id(), "lua", c.lua(), "problems", c.diagnostics().stream().filter(d -> d.severity() != GraphDiagnostic.Severity.INFO)
                .map(d -> map("severity", d.isError() ? "error" : "warning", "message", d.code() + ": " + d.message(), "node", d.location())).toList()));
        }
        out.put("compiled", compiled);
        return v(out);
    }

    private static <T> Object call(Class<?> type, String name, Class<T> parameter, Object argument) {
        try {
            Method m = type.getDeclaredMethod(name, parameter);
            m.setAccessible(true);
            return m.invoke(null, argument);
        } catch (ReflectiveOperationException e) {
            throw new IllegalStateException(e);
        }
    }

    private static final class Strings {
        final Map<String, Integer> ids = new LinkedHashMap<>();
        final Map<UiValue, Integer> objects = new java.util.HashMap<>();
        final List<UiValue> packed = new ArrayList<>();

        /** Long strings once, by number: "@12"; objects of some size too: "#3", their own parts before them. */
        UiValue pack(UiValue v) {
            return switch (v) {
                case UiValue.Str s when s.value().startsWith(LIB) -> pack(UiValue.of("\u0001" + s.value().substring(LIB.length())));
                case UiValue.Str s -> s.value().length() < 4 && !s.value().startsWith("@") && !s.value().startsWith("#") ? s : UiValue.of("@" + ids.computeIfAbsent(s.value(), k -> ids.size()));
                case UiValue.Arr a when !a.items().isEmpty() && a.items().getFirst() == UiValue.NULL -> throw new IllegalStateException("reads like an object: " + a);
                case UiValue.Arr a -> new UiValue.Arr(a.items().stream().map(this::pack).toList());
                case UiValue.Obj o when objects.containsKey(o) -> UiValue.of("#" + objects.get(o));
                case UiValue.Obj o -> {
                    List<UiValue> flat = new ArrayList<>(List.of(UiValue.NULL)); // [nil, key, value, ...]
                    o.fields().forEach((k, x) -> flat.addAll(List.of(pack(UiValue.of(k)), pack(x))));
                    if (o.fields().size() < 2) {
                        yield new UiValue.Arr(flat);
                    }
                    packed.add(new UiValue.Arr(flat));
                    objects.put(o, packed.size() - 1);
                    yield UiValue.of("#" + (packed.size() - 1));
                }
                default -> v;
            };
        }
    }

    public static void main(String[] args) throws Exception {
        ((ch.qos.logback.classic.Logger) org.slf4j.LoggerFactory.getLogger("ROOT")).setLevel(ch.qos.logback.classic.Level.OFF);
        int steps = Integer.parseInt(args[1]);
        List<UiValue> played = new ArrayList<>();
        for (String range : List.of(args).subList(2, args.length)) {
            String[] ends = range.split("-");
            for (long seed = Long.parseLong(ends[0]); seed <= Long.parseLong(ends[ends.length - 1]); seed++) {
                try {
                    played.add(new ScriptTraceGen(seed).play(steps));
                } catch (RuntimeException e) {
                    throw new IllegalStateException("seed " + seed, e);
                }
            }
        }
        Strings strings = new Strings();
        strings.ids.put("\u0001", 0); // what every script begins with, see LIB
        UiValue packed = strings.pack(v(map("widgets", call(NativeUi.class, "widgets", UiRuntimeContext.class, UiRuntimeContext.basic()), "cases", played)));
        try (Arena arena = Arena.ofConfined()) {
            LuaValueWriter w = new LuaValueWriter(arena, 1 << 20);
            w.value(arr(new ArrayList<>(strings.ids.keySet()), packed, LIB, strings.packed));
            Files.write(Path.of(args[0]), w.segment().asSlice(0, w.length()).toArray(ValueLayout.JAVA_BYTE));
        }
        System.out.println(played.size() + " cases, " + played.stream().mapToInt(c -> ((UiValue.Arr) ((UiValue.Obj) c).get("steps")).items().size()).sum() + " steps");
    }
}
