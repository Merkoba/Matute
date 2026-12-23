// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

// Matute's web client (docs/web.md): shows one pane at a time, each pane of
// every tab as a tab of its own, and types into it. It speaks the daemon's
// JSON-RPC protocol (docs/protocol.md) over a WebSocket to matute-web, which
// lets through only what this page needs: watching panes, reading their
// history, and input.

'use strict';

(() => {
    const $ = (id) => document.getElementById(id);

    const el = {
        app: $('app'),
        tabs: $('tabs'),
        infoPlace: $('info-place'),
        infoState: $('info-state'),
        readOnly: $('read-only'),
        controls: $('controls'),
        stage: $('stage'),
        term: $('term'),
        grid: $('grid'),
        rows: $('rows'),
        cursor: $('cursor'),
        history: $('history'),
        empty: $('empty'),
        live: $('live-button'),
        toasts: $('toasts'),
        keys: $('keys'),
        ctrl: $('ctrl-key'),
        composer: $('composer'),
        text: $('text'),
        typeButton: $('type-button'),
        historyButton: $('history-button'),
        smaller: $('smaller-button'),
        larger: $('larger-button'),
        fit: $('fit-button'),
        theme: $('theme-button'),
        gate: $('gate'),
        gateTitle: $('gate-title'),
        gateMessage: $('gate-message'),
        tokenForm: $('token-form'),
        token: $('token'),
        retry: $('retry-button'),
    };

    // localStorage can be unavailable (private windows, blocked storage):
    // the page then works without remembering anything.
    const store = {
        get(key) {
            try {
                return localStorage.getItem(`matute.${key}`);
            } catch {
                return null;
            }
        },

        set(key, value) {
            try {
                if (value === null) {
                    localStorage.removeItem(`matute.${key}`);
                } else {
                    localStorage.setItem(`matute.${key}`, value);
                }
            } catch {
                // Not remembered, then.
            }
        },
    };

    // Modifier bits of pane.input.key (docs/protocol.md §5.2).
    const MOD_SHIFT = 1;
    const MOD_CTRL = 2;
    const MOD_ALT = 4;
    const MOD_SUPER = 8;
    const MOD_CAPS = 16;
    const MOD_NUM = 32;

    // Style flag bits of screen.update (docs/protocol.md §5.3).
    const FLAG_BOLD = 1;
    const FLAG_ITALIC = 2;
    const FLAG_FAINT = 4;
    const FLAG_INVERSE = 16;
    const FLAG_INVISIBLE = 32;
    const FLAG_STRIKE = 64;
    const FLAG_OVERLINE = 128;
    const UNDERLINE_STYLES = [null, 'solid', 'double', 'wavy', 'dotted', 'dashed'];

    // Rows asked for per history page (the daemon's limit is 500).
    const HISTORY_FIRST_PAGE = 300;
    const HISTORY_PAGE = 200;

    // Scrolling past an edge of the terminal (see scrollPast) counts in
    // wheel notches. One notch is this much of a finger's drag, in CSS
    // pixels (once it has moved PULL_SLOP_PX, so that a tap isn't a drag),
    // and this much of a wheel event's delta in pixels (touchpads send many
    // small ones) or in lines; it is worth this many arrow keys to a program
    // that takes those. No single event counts for more than MAX_NOTCHES.
    const PULL_PX = 12;
    const PULL_SLOP_PX = 16;
    const WHEEL_NOTCH_PX = 40;
    const WHEEL_NOTCH_LINES = 3;
    const ARROWS_PER_NOTCH = 3;
    const MAX_NOTCHES = 8;

    // Text sizes, in CSS pixels. Fitted text never gets smaller than
    // FIT_MIN: below that the pane scrolls sideways instead.
    const FONT_MIN = 4;
    const FONT_MAX = 28;
    const FIT_MIN = 6;
    const FIT_MAX = 15;
    const ROW_HEIGHT = 1.3;

    // Seconds between attempts to reconnect.
    const RETRY_DELAYS = [1, 2, 3, 5, 8, 10];

    // How often the page asks the server whether it is still there, and how
    // long it waits for the answer before it starts over with a new
    // connection. A phone that slept or changed networks can hold a socket
    // that looks open and goes nowhere.
    const PING_INTERVAL_MS = 25000;
    const PING_TIMEOUT_MS = 7000;

    const COLOR = /^#[0-9a-f]{6}$/i;

    const state = {
        // From the daemon: the layout and each pane's metadata.
        layout: { tabs: [], active_tab: 0 },
        meta: new Map(),

        // The panes in tab order, each with the tab it belongs to.
        panes: [],

        // The pane on screen, 0 for none.
        pane: 0,

        // A font size the user picked, or null to fit the pane to the screen.
        fontPx: null,

        // The tab icons' settings and symbols (web.ready's "icons"), null
        // until then or when the bridge sends none.
        icons: null,

        // Width of one character per pixel of font size (0.6 for JetBrains Mono).
        ratio: 0.6,

        ctrlArmed: false,
        history: null,

        // web.read_only on the desktop: the daemon takes no input from this
        // page, so it offers none (no keys, no text field, no wheel into
        // programs). Looking, history and the page's own settings stay.
        readOnly: false,

        // Whether the view keeps up with the cursor of a pane taller than
        // the screen: until the user scrolls it out of view.
        follow: true,
    };

    // The pane's screen as last received.
    const term = {
        cols: 0,
        rows: 0,
        rowEls: [],
        historyRows: 0,
        historyDropped: 0,
        cursor: null,

        // What the program in the pane asked for (screen.update's "modes").
        modes: {},
    };

    const conn = {
        socket: null,
        ready: false,
        nextId: 1,
        pending: new Map(),
        attempt: 0,
        timer: 0,
        denied: null,
    };

    // ---------------------------------------------------------------- connection

    function connect() {
        clearTimeout(conn.timer);
        const token = store.get('token');

        if (!token) {
            showGate('token');
            return;
        }

        const scheme = location.protocol === 'https:' ? 'wss' : 'ws';
        const socket = new WebSocket(`${scheme}://${location.host}/ws`);
        conn.socket = socket;

        socket.addEventListener('open', () => {
            // Why the last connection ended stays on the card until one
            // opens again: after a shutdown nothing answers at all.
            conn.denied = null;
            socket.send(JSON.stringify({ jsonrpc: '2.0', method: 'web.auth', params: { token } }));
        });

        socket.addEventListener('message', (event) => {
            if (socket === conn.socket && typeof event.data === 'string') {
                onMessage(event.data);
            }
        });

        socket.addEventListener('close', () => {
            if (socket === conn.socket) {
                onClosed();
            }
        });
    }

    function onClosed() {
        const wasReady = conn.ready;
        conn.socket = null;
        conn.ready = false;

        for (const { reject } of conn.pending.values()) {
            reject(new Error('disconnected'));
        }

        conn.pending.clear();

        // A wrong token is the one thing that trying again can't fix.
        if (conn.denied === 'token') {
            store.set('token', null);
            showGate('token', 'That token was not accepted.');
            return;
        }

        if (wasReady) {
            conn.attempt = 0;
        }

        const delay = RETRY_DELAYS[Math.min(conn.attempt, RETRY_DELAYS.length - 1)];
        conn.attempt += 1;
        conn.timer = setTimeout(connect, delay * 1000);
        showGate(conn.denied || 'lost');
    }

    function onMessage(text) {
        let message;

        try {
            message = JSON.parse(text);
        } catch {
            return;
        }

        if (!message || typeof message !== 'object') {
            return;
        }

        if (typeof message.method === 'string') {
            const handler = notifications[message.method];

            if (handler) {
                handler(message.params || {});
            }

            return;
        }

        const pending = conn.pending.get(message.id);

        if (pending) {
            conn.pending.delete(message.id);

            if (message.error) {
                pending.reject(new Error(message.error.message || 'error'));
            } else {
                pending.resolve(message.result);
            }
        }
    }

    // A request to the daemon; the promise settles with its answer.
    function request(method, params) {
        return new Promise((resolve, reject) => {
            if (!conn.ready) {
                reject(new Error('not connected'));
                return;
            }

            const id = conn.nextId;
            conn.nextId += 1;
            conn.pending.set(id, { resolve, reject });
            conn.socket.send(JSON.stringify({ jsonrpc: '2.0', id, method, params }));
        });
    }

    // Gives up on the connection without waiting for the browser to notice
    // that it is dead, and starts the reconnecting.
    function dropConnection() {
        const socket = conn.socket;

        if (socket) {
            onClosed();
            socket.close();
        }
    }

    // Asks the server for a sign of life; no answer in time drops the connection.
    function checkConnection() {
        if (!conn.ready || document.hidden) {
            return;
        }

        const socket = conn.socket;

        const timer = setTimeout(() => {
            if (socket === conn.socket) {
                dropConnection();
            }
        }, PING_TIMEOUT_MS);

        request('web.ping', {}).then(() => clearTimeout(timer), () => clearTimeout(timer));
    }

    setInterval(checkConnection, PING_INTERVAL_MS);

    function notify(method, params) {
        // Read-only: nothing that is input leaves the page (the daemon
        // would drop it anyway).
        if (state.readOnly && method.startsWith('pane.input.')) {
            return;
        }

        if (conn.ready) {
            conn.socket.send(JSON.stringify({ jsonrpc: '2.0', method, params }));
        }
    }

    // Shows or hides what types into a pane, as the daemon allows.
    function setReadOnly(readOnly) {
        if (state.readOnly === readOnly) {
            return;
        }

        state.readOnly = readOnly;
        el.readOnly.hidden = !readOnly;
        el.controls.hidden = readOnly;
        armCtrl(false);

        // The terminal gets the room the controls had (or gives it back).
        layoutGrid();
    }

    const notifications = {
        'web.ready'(params) {
            conn.ready = true;
            conn.attempt = 0;
            setReadOnly(params.read_only === true);
            state.icons = iconsFrom(params.icons);
            state.meta.clear();

            for (const meta of params.panes || []) {
                state.meta.set(meta.pane, meta);
            }

            hideGate();
            const shown = state.pane;
            setLayout(params.layout);

            // After a reconnect the pane on screen is still there, but this
            // connection hasn't asked for it yet.
            if (shown && state.pane === shown) {
                watch();
            }
        },

        'web.denied'(params) {
            conn.denied = String(params.reason || 'daemon');
        },

        'layout.changed'(params) {
            setLayout(params);
        },

        'pane.meta'(params) {
            state.meta.set(params.pane, params);
            renderTabs();

            if (params.pane === state.pane) {
                renderInfo();
            }
        },

        'screen.update'(params) {
            if (params.pane === state.pane) {
                applyUpdate(params);
            }
        },

        'pane.bell'(params) {
            const tab = el.tabs.querySelector(`[data-pane="${Number(params.pane)}"]`);

            if (tab) {
                tab.classList.remove('bell');

                // Reading a layout property restarts the animation.
                void tab.offsetWidth;
                tab.classList.add('bell');
            }
        },

        'pane.notification'(params) {
            showToast(params.pane, params.title, params.body);
        },

        'session.detached'(params) {
            if (params.reason === 'shutdown') {
                conn.denied = 'shutdown';
            }
        },
    };

    // ---------------------------------------------------------------- gate

    const GATE_TEXT = {
        lost: ['Reconnecting…', 'The connection to Matute was lost.'],
        daemon: ['Matute is not running', 'Its daemon could not be reached on the computer. Trying again…'],
        shutdown: ['Matute was shut down', 'Its sessions were closed on the computer. Trying again…'],
        version: ['Restart Matute', 'The daemon that is running is older than this page. Restart it from the Matute window.'],
    };

    // Shows the card: the token form, or why the page is waiting.
    function showGate(kind, error) {
        // Over the panes (dimmed) once they have been shown, else on its own.
        el.gate.hidden = false;
        el.gate.classList.toggle('over', !el.app.hidden);
        el.tokenForm.hidden = kind !== 'token';
        el.retry.hidden = kind === 'token';

        if (kind === 'token') {
            el.gateTitle.textContent = 'Matute';
            el.gateMessage.textContent = '';

            if (error) {
                el.gateMessage.append(`${error} `);
            }

            const command = document.createElement('code');
            command.textContent = 'matutectl web';
            el.gateMessage.append('Enter the access token. On the computer, ', command, ' prints it.');
            el.token.focus();
            return;
        }

        const [title, message] = GATE_TEXT[kind] || GATE_TEXT.lost;
        el.gateTitle.textContent = title;
        el.gateMessage.textContent = message;
    }

    function hideGate() {
        el.gate.hidden = true;
        el.app.hidden = false;
        measureFont();
    }

    el.tokenForm.addEventListener('submit', (event) => {
        event.preventDefault();
        const token = el.token.value.trim();

        if (token) {
            store.set('token', token);
            el.token.value = '';
            el.tokenForm.hidden = true;
            el.gateMessage.textContent = 'Connecting…';
            conn.attempt = 0;
            connect();
        }
    });

    el.retry.addEventListener('click', () => {
        if (!conn.socket) {
            conn.attempt = 0;
            connect();
        }
    });

    // ---------------------------------------------------------------- tabs

    // The pane ids of a tab's tree, left to right and top to bottom.
    function panesOf(node, out) {
        if (!node) {
            return out;
        }

        if (node.type === 'pane') {
            out.push(node.pane);
        } else {
            for (const child of node.children || []) {
                panesOf(child, out);
            }
        }

        return out;
    }

    function setLayout(layout) {
        state.layout = layout && Array.isArray(layout.tabs) ? layout : { tabs: [], active_tab: 0 };
        state.panes = [];

        for (const tab of state.layout.tabs) {
            const ids = panesOf(tab.root, []);

            ids.forEach((pane, index) => {
                state.panes.push({ pane, tab, index, count: ids.length });
            });
        }

        const known = new Set(state.panes.map((entry) => entry.pane));

        for (const pane of [...state.meta.keys()]) {
            if (!known.has(pane)) {
                state.meta.delete(pane);
            }
        }

        renderTabs();
        el.empty.hidden = state.panes.length > 0;

        if (known.has(state.pane)) {
            return;
        }

        // The pane on screen is gone (or this is the first layout): the one
        // shown last time, else one that waits for an answer, else the
        // desktop's focused pane, else the first.
        const remembered = Number(store.get('pane'));
        const waiting = state.panes.find((entry) => agentOf(entry.pane).state === 'needs_input');
        const active = state.layout.tabs.find((tab) => tab.id === state.layout.active_tab);
        let next = 0;

        if (known.has(remembered)) {
            next = remembered;
        } else if (waiting) {
            next = waiting.pane;
        } else if (active && known.has(active.focused_pane)) {
            next = active.focused_pane;
        } else if (state.panes.length > 0) {
            next = state.panes[0].pane;
        }

        selectPane(next);
    }

    function agentOf(pane) {
        const meta = state.meta.get(pane);
        return (meta && meta.agent) || { state: 'none' };
    }

    // What a pane's tab says: the tab's own name if the user gave it one,
    // else the pane's title.
    function labelOf(entry) {
        const meta = state.meta.get(entry.pane);

        if (entry.tab.custom_name && entry.tab.name) {
            return entry.tab.name;
        }

        return (meta && meta.title) || entry.tab.name || 'shell';
    }

    // The tab colors, in the window's order (protocol::kTabColors): the
    // automatic color of a name is the same one there.
    const TAB_COLORS = ['red', 'orange', 'yellow', 'green', 'teal', 'blue', 'purple', 'pink'];

    // web.ready's "icons" with its word lists as Maps (a word like
    // "constructor" must not find an Object's own properties).
    function iconsFrom(icons) {
        if (!icons || typeof icons !== 'object') {
            return null;
        }

        const map = (object) => new Map(Object.entries(object && typeof object === 'object' ? object : {}).filter(([, text]) => typeof text === 'string'));

        return {
            enabled: icons.enabled !== false,
            home: typeof icons.home === 'string' ? icons.home : '',
            homeSymbol: String(icons.home_symbol || ''),
            rootSymbol: String(icons.root_symbol || ''),
            noLetterSymbol: String(icons.no_letter_symbol || ''),
            words: map(icons.words),
            mine: map(icons.mine),
            colors: map(icons.colors),
        };
    }

    // "/a//b/" -> "/a/b".
    function cleanPath(path) {
        const cleaned = path.replace(/\/{2,}/g, '/');
        return cleaned.length > 1 ? cleaned.replace(/\/$/, '') : cleaned;
    }

    // What a pane's icon comes from, like the window's (client/tab_badge.cpp):
    // the tab's own name, else the last part of the pane's directory ("~" for
    // home), else the tab's name.
    function badgeKey(entry, meta) {
        if (entry.tab.custom_name || !meta || !meta.cwd) {
            return String(entry.tab.name || '').trim();
        }

        const path = cleanPath(String(meta.cwd));

        if (state.icons.home && path === cleanPath(state.icons.home)) {
            return '~';
        }

        return path === '/' ? '/' : path.slice(path.lastIndexOf('/') + 1);
    }

    // A [tabs.symbols] value: a letter or digit shows as the letter.
    function userSymbol(value) {
        if ([...value].length !== 1) {
            return null;
        }

        return /[\p{L}\p{N}]/u.test(value) ? { text: value.toUpperCase(), symbol: false } : { text: value, symbol: true };
    }

    // [tabs.symbols] by the whole text, home and root, [tabs.symbols] by a
    // word, then the built-in words.
    function symbolFor(text) {
        const icons = state.icons;
        const whole = icons.mine.get(text.trim().toLowerCase());
        const found = whole === undefined ? null : userSymbol(whole);

        if (found) {
            return found;
        }

        if (text === '~' && icons.homeSymbol) {
            return { text: icons.homeSymbol, symbol: true };
        }

        if (text === '/' && icons.rootSymbol) {
            return { text: icons.rootSymbol, symbol: true };
        }

        const words = text.toLowerCase().match(/\p{L}+/gu) || [];

        for (const word of words) {
            const mine = icons.mine.has(word) ? userSymbol(icons.mine.get(word)) : null;

            if (mine) {
                return mine;
            }
        }

        for (const word of words) {
            if (icons.words.has(word)) {
                return { text: icons.words.get(word), symbol: true };
            }
        }

        return null;
    }

    // [tabs.colors] by the whole text, then by a word; null for none.
    function colorFor(text) {
        const colors = state.icons.colors;
        const whole = colors.get(text.trim().toLowerCase());

        if (TAB_COLORS.includes(whole)) {
            return whole;
        }

        for (const word of text.toLowerCase().match(/\p{L}+/gu) || []) {
            if (TAB_COLORS.includes(colors.get(word))) {
                return colors.get(word);
            }
        }

        return null;
    }

    // FNV-1a over the UTF-16 code units, as the window does.
    function automaticColor(key) {
        const lower = key.toLowerCase();
        let hash = 0x811c9dc5;

        for (let index = 0; index < lower.length; index += 1) {
            hash = Math.imul((hash ^ lower.charCodeAt(index)) >>> 0, 16777619) >>> 0;
        }

        return TAB_COLORS[hash % TAB_COLORS.length];
    }

    // A pane's icon: the tab's own icon, else its running program's symbol
    // while the tab's name is automatic, else the key's, else the key's
    // first letter or digit. Its color: the tab's, else [tabs.colors], else
    // the automatic one.
    function badgeOf(entry) {
        const meta = state.meta.get(entry.pane);
        const key = badgeKey(entry, meta);
        const color = TAB_COLORS.includes(entry.tab.color) ? entry.tab.color : colorFor(key) || automaticColor(key);
        const program = !entry.tab.custom_name && meta && typeof meta.program === 'string' ? meta.program : '';
        const own = typeof entry.tab.icon === 'string' && entry.tab.icon !== '' ? userSymbol(entry.tab.icon) : null;
        const found = own || (program && symbolFor(program)) || symbolFor(key);

        if (found) {
            return { ...found, color };
        }

        const letter = key.match(/[\p{L}\p{N}]/u);

        if (letter) {
            return { text: letter[0].toUpperCase(), symbol: false, color };
        }

        return { text: state.icons.noLetterSymbol || '·', symbol: state.icons.noLetterSymbol !== '', color };
    }

    function createTab(pane) {
        const tab = document.createElement('button');
        tab.type = 'button';
        tab.className = 'tab';
        tab.dataset.pane = String(pane);
        const dot = document.createElement('span');
        dot.className = 'dot';
        const badge = document.createElement('span');
        badge.className = 'tab-badge';
        badge.setAttribute('aria-hidden', 'true');
        const label = document.createElement('span');
        label.className = 'tab-label';
        const count = document.createElement('span');
        count.className = 'tab-count';
        tab.append(dot, badge, label, count);
        return tab;
    }

    // Brings the tab strip up to date. A pane keeps its element (titles
    // change many times a second while an agent works, and a tab replaced
    // under a finger would swallow the tap); elements only move when the
    // panes or their order changed.
    function renderTabs() {
        const existing = new Map();

        for (const tab of el.tabs.children) {
            existing.set(Number(tab.dataset.pane), tab);
        }

        const nodes = state.panes.map((entry) => {
            const agent = agentOf(entry.pane);
            const tab = existing.get(entry.pane) || createTab(entry.pane);
            const [dot, badge, label, count] = tab.children;
            const text = labelOf(entry);

            // Panes of a split tab say which one of how many they are.
            const position = entry.count > 1 ? `${entry.index + 1}/${entry.count}` : '';

            tab.dataset.state = agent.state;
            tab.setAttribute('aria-current', String(entry.pane === state.pane));
            tab.title = text;
            dot.dataset.state = agent.state;
            badge.hidden = !state.icons || !state.icons.enabled;

            if (!badge.hidden) {
                const icon = badgeOf(entry);

                if (badge.textContent !== icon.text) {
                    badge.textContent = icon.text;
                }

                badge.dataset.color = icon.color;
                badge.classList.toggle('symbol', icon.symbol);
            }

            if (label.textContent !== text) {
                label.textContent = text;
            }

            if (count.textContent !== position) {
                count.textContent = position;
            }

            count.hidden = position === '';
            return tab;
        });

        const unchanged = nodes.length === el.tabs.children.length && nodes.every((tab, index) => tab === el.tabs.children[index]);

        if (!unchanged) {
            el.tabs.replaceChildren(...nodes);
        }

        const waiting = state.panes.filter((entry) => agentOf(entry.pane).state === 'needs_input').length;
        document.title = waiting > 0 ? `(${waiting}) Matute` : 'Matute';
    }

    el.tabs.addEventListener('click', (event) => {
        const tab = event.target.closest('.tab');

        if (tab) {
            selectPane(Number(tab.dataset.pane));
        }
    });

    function selectPane(pane) {
        state.pane = pane;
        closeHistory();
        clearScreen();
        renderInfo();

        for (const tab of el.tabs.children) {
            const current = Number(tab.dataset.pane) === pane;
            tab.setAttribute('aria-current', String(current));

            if (current) {
                tab.scrollIntoView({ block: 'nearest', inline: 'nearest' });
            }
        }

        if (pane) {
            store.set('pane', String(pane));
        }

        watch();
    }

    // Tells the daemon which pane to send: the one on screen, or none while
    // the page is hidden (a locked phone shouldn't keep a stream going).
    function watch() {
        if (!conn.ready) {
            return;
        }

        const panes = state.pane && !document.hidden ? [state.pane] : [];

        // A pane that closed meanwhile: the layout that says so is on its way.
        request('session.watch', { panes }).catch(() => {});
    }

    // Coming back to the page is when a dead connection is most likely.
    document.addEventListener('visibilitychange', () => {
        watch();
        checkConnection();
    });

    const STATE_TEXT = {
        working: 'working',
        needs_input: 'needs input',
        done: 'done',
        idle: 'idle',
    };

    // The line under the tabs: where the pane is and what its agent is up to.
    function renderInfo() {
        const meta = state.meta.get(state.pane);
        const agent = agentOf(state.pane);
        let place = '';

        if (meta) {
            place = meta.remote ? `${meta.remote.host}:${meta.remote.cwd || ''}` : meta.cwd || '';
        }

        // Marks keep a path that starts with "/" in order inside the
        // right-to-left box that shows its end.
        el.infoPlace.textContent = place ? `‎${place}‎` : '';
        el.infoPlace.title = place;
        let text = '';

        if (STATE_TEXT[agent.state]) {
            text = `${agent.name || 'agent'} ${STATE_TEXT[agent.state]}`;

            if (agent.message) {
                text += `: ${agent.message}`;
            }
        }

        el.infoState.textContent = text;
        el.infoState.dataset.state = agent.state;
    }

    function showToast(pane, title, body) {
        const toast = document.createElement('button');
        toast.type = 'button';
        toast.className = 'toast';
        const head = document.createElement('span');
        head.className = 'toast-title';
        head.textContent = String(title || 'Notification');
        const text = document.createElement('span');
        text.className = 'toast-body';
        text.textContent = String(body || '');
        toast.append(head, text);

        toast.addEventListener('click', () => {
            toast.remove();

            if (state.panes.some((entry) => entry.pane === pane)) {
                selectPane(pane);
            }
        });

        el.toasts.append(toast);
        setTimeout(() => toast.remove(), 6000);

        while (el.toasts.children.length > 3) {
            el.toasts.firstChild.remove();
        }
    }

    // ---------------------------------------------------------------- screen

    function clearScreen() {
        term.cols = 0;
        term.rows = 0;
        term.rowEls = [];
        term.cursor = null;
        term.modes = {};
        state.follow = true;
        el.rows.replaceChildren();
        el.cursor.hidden = true;
        updateLiveButton();
    }

    function blankRow() {
        const row = document.createElement('div');
        row.className = 'row';
        return row;
    }

    // Characters the terminal font draws exactly one cell wide: ASCII, the
    // Latin blocks, box drawing and block elements. Anything else gets a
    // cell of its own, so a glyph from another font can't shift its row.
    function isPlain(text) {
        const code = text.codePointAt(0);
        return text.length === 1 && ((code >= 0x20 && code < 0x7f) || (code >= 0xa0 && code < 0x250) || (code >= 0x2500 && code < 0x25a0));
    }

    function applyStyle(span, style) {
        if (!style) {
            return;
        }

        const flags = style.flags || 0;
        let fg = COLOR.test(style.fg) ? style.fg : null;
        let bg = COLOR.test(style.bg) ? style.bg : null;

        if (flags & FLAG_INVERSE) {
            const swapped = bg || 'var(--term-bg)';
            bg = fg || 'var(--term-fg)';
            fg = swapped;
        }

        if (flags & FLAG_INVISIBLE) {
            fg = 'transparent';
        } else if (flags & FLAG_FAINT) {
            fg = `color-mix(in srgb, ${fg || 'var(--term-fg)'} 60%, transparent)`;
        }

        if (fg) {
            span.style.color = fg;
        }

        if (bg) {
            span.style.backgroundColor = bg;
        }

        if (flags & FLAG_BOLD) {
            span.style.fontWeight = '700';
        }

        if (flags & FLAG_ITALIC) {
            span.style.fontStyle = 'italic';
        }

        const underline = UNDERLINE_STYLES[(flags >> 8) & 7];
        const lines = [];

        if (underline) {
            lines.push('underline');
            span.style.textDecorationStyle = underline;

            if (COLOR.test(style.ul)) {
                span.style.textDecorationColor = style.ul;
            }
        }

        if (flags & FLAG_STRIKE) {
            lines.push('line-through');
        }

        if (flags & FLAG_OVERLINE) {
            lines.push('overline');
        }

        if (lines.length > 0) {
            span.style.textDecorationLine = lines.join(' ');
        }
    }

    // A span exactly `cells` cells wide.
    function cellSpan(text, cells, style, single) {
        const span = document.createElement('span');
        span.textContent = text;
        span.style.width = `calc(var(--cw) * ${cells})`;

        if (single) {
            span.className = 'cell';
        }

        applyStyle(span, style);
        return span;
    }

    // One row of a screen.update or a history page as an element.
    function buildRow(line, styles) {
        const row = blankRow();
        let x = 0;

        for (const run of line.runs || []) {
            const start = Number(run.x) || 0;
            const width = run.w === 2 ? 2 : 1;
            const style = styles[run.s];
            const cells = Array.isArray(run.g) ? run.g.map(String) : Array.from(String(run.t || ''));

            // Cells no run covers are blank; real spaces, so that copied
            // text keeps its columns.
            if (start > x) {
                row.append(cellSpan(' '.repeat(start - x), start - x, null, false));
            }

            let plain = '';

            const flush = () => {
                if (plain) {
                    row.append(cellSpan(plain, plain.length, style, false));
                    plain = '';
                }
            };

            for (const cell of cells) {
                if (width === 1 && isPlain(cell)) {
                    plain += cell;
                } else {
                    flush();
                    row.append(cellSpan(cell, width, style, true));
                }
            }

            flush();
            x = start + cells.length * width;
        }

        return row;
    }

    function setColors(colors) {
        const set = (name, value) => {
            if (COLOR.test(value)) {
                el.stage.style.setProperty(name, value);
            }
        };

        set('--term-fg', colors.foreground);
        set('--term-bg', colors.background);
        set('--term-cursor', colors.cursor || colors.foreground);
    }

    function applyUpdate(update) {
        const cols = Number(update.cols) || 0;
        const rows = Number(update.rows) || 0;
        const resized = cols !== term.cols || rows !== term.rows;

        if (update.colors) {
            setColors(update.colors);
        }

        // A full update (and a new size) replaces everything: rows it
        // doesn't list are blank.
        if (update.full || resized) {
            term.cols = cols;
            term.rows = rows;
            term.rowEls = Array.from({ length: rows }, blankRow);
            el.rows.replaceChildren(...term.rowEls);
        }

        const styles = Array.isArray(update.styles) ? update.styles : [];

        for (const line of update.lines || []) {
            const old = term.rowEls[line.y];

            if (old) {
                const row = buildRow(line, styles);
                old.replaceWith(row);
                term.rowEls[line.y] = row;
            }
        }

        term.historyRows = Number(update.history_rows) || 0;
        term.historyDropped = Number(update.history_dropped) || 0;
        term.cursor = update.cursor || null;
        term.modes = update.modes || {};

        if (resized) {
            layoutGrid();
        }

        placeCursor();
        followCursor();
    }

    function placeCursor() {
        const cursor = term.cursor;

        if (!cursor || !cursor.visible || !cursor.in_viewport) {
            el.cursor.hidden = true;
            return;
        }

        el.cursor.hidden = false;
        el.cursor.dataset.shape = cursor.style || 'block';
        el.cursor.dataset.blink = String(Boolean(cursor.blink));
        el.cursor.style.left = `calc(var(--cw) * ${Number(cursor.x) || 0})`;
        el.cursor.style.top = `calc(var(--rh) * ${Number(cursor.y) || 0})`;
        el.cursor.style.width = cursor.style === 'bar' ? '' : `calc(var(--cw) * ${cursor.wide ? 2 : 1})`;
    }

    // Keeps the cursor's row in view when the pane is taller than the
    // screen, unless the user scrolled away from it.
    function followCursor() {
        // A pane that now fits the screen (it got shorter, the text smaller)
        // can't be scrolled away from its cursor, and may not scroll again
        // to say so.
        if (!state.history && !state.follow && el.term.scrollHeight <= el.term.clientHeight) {
            state.follow = true;
            updateLiveButton();
        }

        if (state.history || !state.follow || !term.cursor) {
            return;
        }

        const row = term.rowEls[term.cursor.y];

        if (row && el.term.scrollHeight > el.term.clientHeight) {
            row.scrollIntoView({ block: 'nearest', inline: 'nearest' });
        }
    }

    // Goes back to keeping up with the cursor: a new pane, typing, leaving
    // the history.
    function resumeFollowing() {
        state.follow = true;
        updateLiveButton();
        followCursor();
    }

    // The pill in the lower right corner: back to live from the history, or
    // back down to the cursor of a pane scrolled away from it (as the
    // window's Bottom button).
    // Runs on every scroll event: the text is only written when it changes,
    // as writing it lays the page out again.
    function updateLiveButton() {
        const text = state.history ? 'Back to live' : '↓ Bottom';
        el.live.hidden = !state.history && state.follow;

        if (el.live.textContent !== text) {
            el.live.textContent = text;
        }
    }

    // Following stops when a scroll leaves the cursor's row out of view and
    // starts again when one brings it back. Scrolling to the cursor (ours)
    // leaves it in view, so this needs no telling who scrolled, and it
    // covers what sends no wheel or touch events: scrollbars, a pan that the
    // browser took over, keys.
    el.term.addEventListener('scroll', () => {
        const row = term.cursor && term.rowEls[term.cursor.y];

        if (state.history || !row) {
            return;
        }

        const box = el.term.getBoundingClientRect();
        const rect = row.getBoundingClientRect();
        state.follow = rect.top >= box.top - 1 && rect.bottom <= box.bottom + 1;
        updateLiveButton();
    }, { passive: true });

    // ---------------------------------------------------------------- text size

    // Measures how wide the terminal font's characters are.
    function measureFont() {
        const probe = document.createElement('span');
        probe.textContent = '0'.repeat(50);
        probe.style.position = 'absolute';
        probe.style.visibility = 'hidden';
        probe.style.whiteSpace = 'pre';
        probe.style.fontSize = '100px';
        el.term.append(probe);
        const width = probe.getBoundingClientRect().width;
        probe.remove();

        if (width > 0) {
            state.ratio = width / 50 / 100;
        }

        layoutGrid();
    }

    // Sets the size of a cell: the user's font size, or the largest at
    // which the pane's columns fit the screen. Cells are a whole number of
    // device pixels wide, so that backgrounds of neighboring runs meet.
    function layoutGrid() {
        const dpr = window.devicePixelRatio || 1;
        const cols = Math.max(term.cols, 1);
        const style = getComputedStyle(el.term);
        const available = el.term.clientWidth - parseFloat(style.paddingLeft) - parseFloat(style.paddingRight);
        let font = state.fontPx;

        if (!font) {
            font = Math.min(FIT_MAX, Math.max(FIT_MIN, available / cols / state.ratio));
        }

        const cell = Math.max(1, Math.floor(font * state.ratio * dpr)) / dpr;
        const size = cell / state.ratio;
        const row = Math.ceil(size * ROW_HEIGHT * dpr) / dpr;
        el.term.style.setProperty('--cw', `${cell}px`);
        el.term.style.setProperty('--rh', `${row}px`);
        el.term.style.fontSize = `${size}px`;
        el.grid.style.width = `${cell * cols}px`;
        el.history.style.width = `${cell * cols}px`;
        el.fit.setAttribute('aria-pressed', String(!state.fontPx));
        updateTouchMode();

        // A new size may leave the cursor out of view, or the whole pane in it.
        followCursor();
    }

    // While the whole pane fits there is nothing for a finger to pan, and a
    // drag is ours to turn into wheel notches (see scrollPast): the browser
    // is told so, or it may take the drag for a gesture of its own and stop
    // reporting it halfway. A pane that scrolls keeps the browser's panning.
    function updateTouchMode() {
        const fits = !state.history && el.term.scrollHeight <= el.term.clientHeight && el.term.scrollWidth <= el.term.clientWidth;
        el.term.classList.toggle('fits', fits);
    }

    function currentFont() {
        return parseFloat(el.term.style.fontSize) || 12;
    }

    function setFont(size) {
        state.fontPx = size ? Math.min(FONT_MAX, Math.max(FONT_MIN, size)) : null;
        store.set('font', state.fontPx ? String(state.fontPx) : null);
        layoutGrid();
    }

    // One step smaller (-1) or larger (+1): 15%, or one device pixel per
    // cell where 15% is less than that (small text on an ordinary screen),
    // since cells are whole pixels and the size would otherwise not change.
    function stepFont(direction) {
        const dpr = window.devicePixelRatio || 1;
        const cell = parseFloat(el.term.style.getPropertyValue('--cw')) || 0;
        const scaled = direction > 0 ? currentFont() * 1.15 : currentFont() / 1.15;
        const pixel = (Math.round(cell * dpr) + direction + 0.01) / dpr / state.ratio;
        setFont(direction > 0 ? Math.max(scaled, pixel) : Math.min(scaled, pixel));
    }

    el.smaller.addEventListener('click', () => stepFont(-1));
    el.larger.addEventListener('click', () => stepFont(1));
    el.fit.addEventListener('click', () => setFont(null));
    window.addEventListener('resize', layoutGrid);

    // ---------------------------------------------------------------- history

    // History is a snapshot: the last rows of the pane (scrollback and
    // screen) as they were when it was opened, with older pages loaded as
    // the user scrolls up. The live screen carries on underneath. `lift` is
    // how far above its end it opens, in pixels: the screen it opens on is
    // the one that was there already, so a scroll that opened it has to
    // move something.
    function openHistory(lift = 0) {
        if (!state.pane || !conn.ready || state.history) {
            return;
        }

        const total = term.historyRows + term.rows;
        const from = Math.max(0, total - HISTORY_FIRST_PAGE);

        state.history = {
            pane: state.pane,

            // The oldest row loaded, numbered as of the page that had `dropped`.
            oldest: total,
            dropped: term.historyDropped,
            loading: false,
            complete: false,
        };

        el.history.replaceChildren();
        el.history.hidden = false;
        el.grid.hidden = true;
        updateLiveButton();
        el.historyButton.setAttribute('aria-pressed', 'true');
        updateTouchMode();

        loadHistory(from, total - from).then(() => {
            el.term.scrollTop = el.term.scrollHeight - el.term.clientHeight - lift;
        });
    }

    function closeHistory() {
        if (!state.history) {
            return;
        }

        state.history = null;
        el.history.hidden = true;
        el.history.replaceChildren();
        el.grid.hidden = false;
        updateLiveButton();
        el.historyButton.setAttribute('aria-pressed', 'false');
        updateTouchMode();
        el.term.scrollTop = el.term.scrollHeight;
        resumeFollowing();
    }

    // Loads rows [from, from + count) and puts them above what is there.
    async function loadHistory(from, count) {
        const history = state.history;

        if (!history || history.loading || history.complete || count <= 0) {
            return;
        }

        history.loading = true;
        let page;

        try {
            page = await request('pane.read_rows', { pane: history.pane, from, count: Math.min(count, 500) });
        } catch {
            page = null;
        }

        // Closed, or another pane's by now.
        if (state.history !== history) {
            return;
        }

        history.loading = false;

        if (!page) {
            return;
        }

        // Rows dropped off the top of the scrollback since the last page
        // moved every row number up by that many.
        const dropped = Number(page.history_dropped) || 0;
        const limit = history.oldest - Math.max(0, dropped - history.dropped);
        const styles = Array.isArray(page.styles) ? page.styles : [];
        const lines = new Map();

        for (const line of page.rows || []) {
            lines.set(line.y, line);
        }

        const rows = [];

        for (let y = from; y < Math.min(from + count, limit); y += 1) {
            rows.push(lines.has(y) ? buildRow(lines.get(y), styles) : blankRow());
        }

        history.dropped = dropped;
        history.oldest = rows.length > 0 ? from : limit;
        history.complete = history.oldest <= 0;

        // Prepending must not move what the user is looking at.
        const before = el.term.scrollHeight;
        const note = el.history.querySelector('.history-note');

        if (note) {
            note.remove();
        }

        el.history.prepend(...rows);

        if (history.complete) {
            const top = document.createElement('div');
            top.className = 'history-note';
            top.textContent = 'Start of the history';
            el.history.prepend(top);
        }

        el.term.scrollTop += el.term.scrollHeight - before;
    }

    el.term.addEventListener('scroll', () => {
        const history = state.history;

        if (history && !history.loading && !history.complete && el.term.scrollTop < 400) {
            const from = Math.max(0, history.oldest - HISTORY_PAGE);
            loadHistory(from, history.oldest - from);
        }
    }, { passive: true });

    // The cell under a point of the window, as pane.input.mouse wants it
    // ("cells": fractions count, 2.5 is the middle of the third cell).
    function cellAt(clientX, clientY) {
        const box = el.grid.getBoundingClientRect();
        const cell = parseFloat(el.term.style.getPropertyValue('--cw')) || 1;
        const row = parseFloat(el.term.style.getPropertyValue('--rh')) || 1;
        const within = (value, cells) => Math.min(Math.max(value, 0), Math.max(cells, 1) - 0.01);
        return { x: within((clientX - box.left) / cell, term.cols), y: within((clientY - box.top) / row, term.rows) };
    }

    // Scrolling past an edge of what the page shows: `direction` is -1 for
    // up and +1 for down, `notches` how many wheel steps of it there are
    // (may be 0: not a whole one yet) and `point` where the pointer is.
    // Like the window, a program that asked for the mouse gets the wheel
    // (Shift keeps it from it), one that fills the screen gets arrow keys,
    // and a shell's screen scrolls into its history, which scrolling down
    // past its end leaves again. So the wheel and a finger work when the
    // whole pane fits the screen and nothing scrolls by itself.
    function scrollPast(direction, notches, point, shift) {
        const history = state.history;

        // Positions are fractions of a pixel on a scaled screen.
        const atTop = el.term.scrollTop < 2;
        const atEnd = el.term.scrollTop + el.term.clientHeight > el.term.scrollHeight - 2;

        if (history) {
            if (direction > 0 && !history.loading && atEnd) {
                closeHistory();
            }

            return;
        }

        if (!(direction < 0 ? atTop : atEnd)) {
            return;
        }

        // Read-only, the wheel can't go to the program: it opens the
        // history, as it does over a shell.
        if (state.readOnly) {
            if (direction < 0 && term.historyRows > 0) {
                openHistory(3 * (parseFloat(el.term.style.getPropertyValue('--rh')) || 0));
            }

            return;
        }

        if (term.modes.mouse_tracking && !shift) {
            const at = cellAt(point.x, point.y);

            for (let i = 0; i < notches; i += 1) {
                notify('pane.input.mouse', {
                    pane: state.pane,
                    action: 'press',
                    button: direction < 0 ? 'wheel_up' : 'wheel_down',
                    mods: 0,
                    x: at.x,
                    y: at.y,
                    cells: true,
                });
            }
        } else if (term.modes.alt_screen && term.modes.alt_scroll) {
            for (let i = 0; i < notches * ARROWS_PER_NOTCH; i += 1) {
                notify('pane.input.key', {
                    pane: state.pane,
                    action: 'press',
                    code: direction < 0 ? 'ArrowUp' : 'ArrowDown',
                    mods: 0,
                    consumed_mods: 0,
                    text: '',
                    unshifted: 0,
                });
            }
        } else if (direction < 0 && term.historyRows > 0) {
            openHistory(3 * (parseFloat(el.term.style.getPropertyValue('--rh')) || 0));
        }
    }

    // Wheel travel that hasn't made a whole notch yet (touchpads send small steps).
    let wheelRest = 0;

    // A wheel event comes before the scrolling it causes, so the notch that
    // reaches an edge doesn't count as going past it. Ctrl+wheel zooms the page.
    el.term.addEventListener('wheel', (event) => {
        if (!event.deltaY || event.ctrlKey) {
            return;
        }

        // In pixels, lines or pages, depending on the browser and the device.
        const unit = [WHEEL_NOTCH_PX, WHEEL_NOTCH_LINES, 1][event.deltaMode] || WHEEL_NOTCH_PX;

        // Turning back starts over.
        if (Math.sign(wheelRest) !== Math.sign(event.deltaY)) {
            wheelRest = 0;
        }

        wheelRest += event.deltaY / unit;
        const notches = Math.min(Math.trunc(Math.abs(wheelRest)), MAX_NOTCHES);
        wheelRest -= Math.sign(wheelRest) * Math.trunc(Math.abs(wheelRest));
        scrollPast(Math.sign(event.deltaY), notches, { x: event.clientX, y: event.clientY }, event.shiftKey);
    }, { passive: true });

    // A one-finger drag: where it stood when it last counted as a notch (or
    // started), and whether it has moved far enough to be a drag at all.
    let pullStart = null;
    let pulling = false;

    el.term.addEventListener('touchstart', (event) => {
        pullStart = event.touches.length === 1 ? event.touches[0].clientY : null;
        pulling = false;
    }, { passive: true });

    // A finger moves the other way from the content: down scrolls up. Every
    // PULL_PX of the drag is one notch, for as long as it goes on; what is
    // left over counts toward the next one, so a slow drag loses nothing.
    el.term.addEventListener('touchmove', (event) => {
        if (pullStart === null || event.touches.length !== 1) {
            return;
        }

        const touch = event.touches[0];

        if (!pulling) {
            if (Math.abs(touch.clientY - pullStart) < PULL_SLOP_PX) {
                return;
            }

            pulling = true;
            pullStart += Math.sign(touch.clientY - pullStart) * PULL_SLOP_PX;
        }

        const moved = touch.clientY - pullStart;
        const whole = Math.trunc(Math.abs(moved) / PULL_PX);

        if (whole > 0) {
            pullStart += Math.sign(moved) * whole * PULL_PX;
            scrollPast(moved > 0 ? -1 : 1, Math.min(whole, MAX_NOTCHES), { x: touch.clientX, y: touch.clientY }, false);
        }
    }, { passive: true });

    el.historyButton.addEventListener('click', () => {
        if (state.history) {
            closeHistory();
        } else {
            openHistory();
        }
    });

    el.live.addEventListener('click', () => {
        if (state.history) {
            closeHistory();
        } else {
            resumeFollowing();
        }
    });

    // ---------------------------------------------------------------- input

    // Where a US keyboard puts each character that isn't a letter or digit:
    // the key's W3C code, and whether it takes Shift.
    const PUNCTUATION = {
        ' ': ['Space', false],
        '-': ['Minus', false],
        '_': ['Minus', true],
        '=': ['Equal', false],
        '+': ['Equal', true],
        '[': ['BracketLeft', false],
        '{': ['BracketLeft', true],
        ']': ['BracketRight', false],
        '}': ['BracketRight', true],
        '\\': ['Backslash', false],
        '|': ['Backslash', true],
        ';': ['Semicolon', false],
        ':': ['Semicolon', true],
        "'": ['Quote', false],
        '"': ['Quote', true],
        ',': ['Comma', false],
        '<': ['Comma', true],
        '.': ['Period', false],
        '>': ['Period', true],
        '/': ['Slash', false],
        '?': ['Slash', true],
        '`': ['Backquote', false],
        '~': ['Backquote', true],
    };

    // The character a key types without Shift: a typed letter says so
    // itself (whatever the layout); else what the key is on a US keyboard,
    // 0 if unknown.
    function unshiftedOf(code, typed) {
        if (typed && typed.toLowerCase() !== typed.toUpperCase() && Array.from(typed).length === 1) {
            return typed.toLowerCase().codePointAt(0);
        }

        if (/^Key[A-Z]$/.test(code)) {
            return code.charCodeAt(3) + 32;
        }

        if (/^Digit[0-9]$/.test(code)) {
            return code.charCodeAt(5);
        }

        for (const [character, [name, shifted]] of Object.entries(PUNCTUATION)) {
            if (name === code && !shifted) {
                return character.codePointAt(0);
            }
        }

        return 0;
    }

    function sendKey(code, mods, text) {
        // Read-only, a key does nothing at all: it doesn't leave the history either.
        if (!state.pane || state.readOnly) {
            return;
        }

        closeHistory();
        resumeFollowing();
        const typed = text || '';
        const unshifted = unshiftedOf(code, typed);

        // Shift is "consumed" when it changed the character the key types.
        const consumed = mods & MOD_SHIFT && typed.length === 1 && typed.codePointAt(0) !== unshifted ? MOD_SHIFT : 0;

        notify('pane.input.key', {
            pane: state.pane,
            action: 'press',
            code,
            mods,
            consumed_mods: consumed,
            text: typed,
            unshifted,
        });
    }

    function sendText(text) {
        if (state.pane && text && !state.readOnly) {
            closeHistory();
            resumeFollowing();
            notify('pane.input.text', { pane: state.pane, text });
        }
    }

    function armCtrl(armed) {
        state.ctrlArmed = armed;
        el.ctrl.setAttribute('aria-pressed', String(armed));
    }

    // Ctrl + a typed character, as the key it is on a US keyboard.
    function sendCtrlCharacter(character) {
        if (/^[a-z]$/i.test(character)) {
            sendKey(`Key${character.toUpperCase()}`, MOD_CTRL, '');
        } else if (/^[0-9]$/.test(character)) {
            sendKey(`Digit${character}`, MOD_CTRL, '');
        } else if (PUNCTUATION[character]) {
            const [code, shifted] = PUNCTUATION[character];
            sendKey(code, MOD_CTRL | (shifted ? MOD_SHIFT : 0), '');
        }
    }

    // The key row. The buttons never take focus, so the on-screen keyboard
    // stays as it is while they are tapped.
    el.keys.addEventListener('pointerdown', (event) => {
        if (event.target.closest('.key')) {
            event.preventDefault();
        }
    });

    el.keys.addEventListener('click', (event) => {
        const key = event.target.closest('.key');

        if (!key) {
            return;
        }

        if (key === el.ctrl) {
            armCtrl(!state.ctrlArmed);
            return;
        }

        const mods = (Number(key.dataset.mods) || 0) | (state.ctrlArmed ? MOD_CTRL : 0);
        sendKey(key.dataset.code, mods, '');
        armCtrl(false);
    });

    // With Ctrl armed, the next character typed into the field is sent as
    // Ctrl+that key instead of being added to the text.
    el.text.addEventListener('beforeinput', (event) => {
        if (state.ctrlArmed && event.inputType === 'insertText' && event.data) {
            event.preventDefault();
            sendCtrlCharacter(Array.from(event.data)[0]);
            armCtrl(false);
        }
    });

    // On-screen keyboards that compose words (most of Android's) add the
    // character in a way that can't be stopped beforehand: take it back out
    // of the field once it is in.
    el.text.addEventListener('input', (event) => {
        if (!state.ctrlArmed || !event.data) {
            return;
        }

        sendCtrlCharacter(Array.from(event.data).pop());
        armCtrl(false);

        if (el.text.value.endsWith(event.data)) {
            el.text.value = el.text.value.slice(0, -event.data.length);
        }
    });

    // Send and Type don't take the focus either: the keyboard stays open.
    el.composer.addEventListener('pointerdown', (event) => {
        if (event.target.closest('.button')) {
            event.preventDefault();
        }
    });

    // Send: the text, then Enter. With an empty field, just Enter.
    el.composer.addEventListener('submit', (event) => {
        event.preventDefault();
        sendText(el.text.value);
        el.text.value = '';
        sendKey('Enter', 0, '');
    });

    // Type: the text alone, for answers that are a single key ("y", "2").
    el.typeButton.addEventListener('click', () => {
        sendText(el.text.value);
        el.text.value = '';
        el.text.focus();
    });

    function modsOf(event) {
        return (event.shiftKey ? MOD_SHIFT : 0)
            | (event.ctrlKey ? MOD_CTRL : 0)
            | (event.altKey ? MOD_ALT : 0)
            | (event.metaKey ? MOD_SUPER : 0)
            | (event.getModifierState('CapsLock') ? MOD_CAPS : 0)
            | (event.getModifierState('NumLock') ? MOD_NUM : 0);
    }

    // With a real keyboard: click the terminal and type, as in the desktop
    // window. Every key goes to the pane except the ones the browser needs.
    el.term.addEventListener('keydown', (event) => {
        // Input methods compose text first; it arrives with compositionend.
        if (event.isComposing || event.key === 'Process' || !event.code) {
            return;
        }

        // The browser's and the system's own shortcuts.
        if (event.metaKey) {
            return;
        }

        // Ctrl+C copies when text is selected, as it does everywhere else
        // on a page; without a selection it interrupts.
        if (event.ctrlKey && !event.shiftKey && event.code === 'KeyC' && String(getSelection()) !== '') {
            return;
        }

        // Ctrl+V and Ctrl+Shift+V paste (the paste event below sends it).
        if (event.ctrlKey && event.code === 'KeyV') {
            return;
        }

        event.preventDefault();
        // AltGr reports as Ctrl+Alt on some systems, and types a character.
        const typing = !event.ctrlKey || event.getModifierState('AltGraph');
        const printable = Array.from(event.key).length === 1 && typing;
        sendKey(event.code, modsOf(event), printable ? event.key : '');
    });

    el.term.addEventListener('compositionend', (event) => {
        sendText(event.data);
    });

    el.term.addEventListener('paste', (event) => {
        event.preventDefault();
        const text = event.clipboardData ? event.clipboardData.getData('text/plain') : '';

        if (state.pane && text && !state.readOnly) {
            closeHistory();
            resumeFollowing();
            notify('pane.input.paste', { pane: state.pane, text, source: 'clipboard' });
        }
    });

    // ---------------------------------------------------------------- theme

    function setTheme(theme) {
        document.documentElement.dataset.theme = theme;
        const meta = document.querySelector('meta[name="theme-color"]');

        if (meta) {
            meta.content = theme === 'light' ? '#f0f1f5' : '#13151a';
        }
    }

    el.theme.addEventListener('click', () => {
        const next = document.documentElement.dataset.theme === 'light' ? 'dark' : 'light';
        store.set('theme', next);
        setTheme(next);
    });

    // ---------------------------------------------------------------- start

    // Phones shrink the visible area when the keyboard opens without always
    // resizing the page: follow the visual viewport so the text field stays
    // above the keyboard.
    function fitViewport() {
        const viewport = window.visualViewport;

        if (viewport) {
            document.documentElement.style.setProperty('--app-height', `${viewport.height}px`);
            window.scrollTo(0, 0);
            layoutGrid();
        }
    }

    if (window.visualViewport) {
        window.visualViewport.addEventListener('resize', fitViewport);
        fitViewport();
    }

    setTheme(store.get('theme') || (window.matchMedia('(prefers-color-scheme: light)').matches ? 'light' : 'dark'));
    state.fontPx = Number(store.get('font')) || null;

    // The token can come in the address ("/#token=..."), which is how
    // `matutectl web` prints it. The fragment never leaves the browser, and
    // it is taken out of the address bar and the history right away.
    const fragment = new URLSearchParams(location.hash.slice(1));

    if (fragment.get('token')) {
        store.set('token', fragment.get('token'));
        history.replaceState(null, '', location.pathname);
    }

    // The fonts decide the size of everything; measure again once they are in.
    if (document.fonts && document.fonts.load) {
        document.fonts.load('16px "Matute Mono"').then(measureFont, () => {});
    }

    connect();
})();
