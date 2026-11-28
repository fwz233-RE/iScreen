(function () {
  'use strict';

  const params = new URLSearchParams(window.location.search);
  const isFlyout = params.get('view') === 'flyout';
  const windowsHost = window.chrome?.webview;
  const macHost = window.webkit?.messageHandlers?.iscreen;
  const isMac = !!macHost;
  if (isMac) document.documentElement.classList.add('mac-host');

  const SEEDS = {
    iris: '#7C8CF8',
    terracotta: '#E58E6B',
    jade: '#1BD974',
    ocean: '#0EA5E9',
    amber: '#F59E0B',
    codex: '#7C8CF8',
    claude: '#E58E6B',
    wechat: '#1BD974'
  };

  let appState = {
    running: false,
    stopping: false,
    supportsNotifications: !isMac,
    supportsMic: !isMac,
    supportsAutoStart: !isMac,
    supportsBalance: !isMac,
    supportsMemoryTrim: !isMac,
    discovering: false,
    usbPorts: [],
    deviceBadge: '',
    statusText: '',
    paired: false,
    hasApiKey: false,
    autoModeByScreen: !isMac,
    manualMode: isMac ? 'wake_word' : 'sys_mic',
    effectiveMode: isMac ? 'wake_word' : 'sys_mic',
    micDevice: '',
    micEndpoint: '',
    micCapturing: false,
    micDriverBundled: false,
    micDriverInstalled: false,
    micDriverReady: false,
    micProvisioning: false,
    micDriverMessage: '',
    autoStart: false,
    displayAwake: true,
    sessionUnlocked: true,
    notifPermStatus: 'checking',
    discoveredApps: [],
    liveNotifs: [],
    disabledSources: [],
    rules: [],
    ruleVersion: 1,
    recentRecords: [],
    recentHits: [],
    voiceMetrics: '',
    themeMode: 'system',
    seedId: 'system',
    sysAccentHex: '#0067C0',
    sysDark: false,
    memoryInfo: '',
    dsBalanceStatus: 'idle',
    dsBalanceAvailable: false,
    dsBalanceDisplay: '',
    dsBalanceDetail: '',
    dsBalanceUpdatedAt: ''
  };

  let primaryHexForCanvas = '#7C8CF8';
  let homeHeightFitted = false;
  let sourcesExpanded = false;

  function fitWindowToHomeOnce() {
    if (isFlyout || homeHeightFitted) return;
    const page = document.getElementById('page-device');
    const titlebar = document.getElementById('titlebar-drag');
    const stage = document.querySelector('.stage');
    const workspace = document.querySelector('.workspace');
    if (!page || !titlebar || !stage || !workspace) return;
    homeHeightFitted = true;
    requestAnimationFrame(() => {
      const wasActive = page.classList.contains('active');
      if (!wasActive) page.classList.add('active');
      const stStyle = getComputedStyle(stage);
      const wsStyle = getComputedStyle(workspace);
      const cssHeight = page.scrollHeight
        + parseFloat(stStyle.paddingTop || '0')
        + parseFloat(stStyle.paddingBottom || '0')
        + parseFloat(wsStyle.paddingTop || '0')
        + parseFloat(wsStyle.paddingBottom || '0')
        + titlebar.offsetHeight;
      if (!wasActive) page.classList.remove('active');
      const dpr = window.devicePixelRatio || 1;
      const physicalHeight = Math.ceil(cssHeight * dpr);
      if (physicalHeight > 300) {
        sendHost({ cmd: 'fit_home_height', physicalHeight });
      }
    });
  }

  function sendHost(payload) {
    if (windowsHost) windowsHost.postMessage(payload);
    else if (macHost) macHost.postMessage(payload);
  }

  // ==================== OKLCH / M3 DYNAMIC COLOR ENGINE ====================
  function srgbToLinear(c) {
    const v = c / 255.0;
    return v <= 0.04045 ? v / 12.92 : Math.pow((v + 0.055) / 1.055, 2.4);
  }

  function linearToSrgb(v) {
    const c = Math.max(0, Math.min(1, v));
    const u = c <= 0.0031308 ? 12.92 * c : 1.055 * Math.pow(c, 1 / 2.4) - 0.055;
    return Math.round(Math.max(0, Math.min(255, u * 255)));
  }

  function parseHex(hex) {
    const h = (hex || '#2F5BD8').replace('#', '').trim();
    if (h.length !== 6) return [47, 91, 216];
    return [parseInt(h.slice(0, 2), 16), parseInt(h.slice(2, 4), 16), parseInt(h.slice(4, 6), 16)];
  }

  function toHex(r, g, b) {
    return '#' + [r, g, b].map(v => v.toString(16).padStart(2, '0')).join('');
  }

  function rgbToOklch(r, g, b) {
    const lr = srgbToLinear(r), lg = srgbToLinear(g), lb = srgbToLinear(b);
    const l_ = Math.cbrt(0.4122214708 * lr + 0.5363325363 * lg + 0.0514459929 * lb);
    const m_ = Math.cbrt(0.2119034982 * lr + 0.6806995451 * lg + 0.1073969566 * lb);
    const s_ = Math.cbrt(0.0883024619 * lr + 0.2817188376 * lg + 0.6299787005 * lb);
    const a = 1.9779984951 * l_ - 2.4285922050 * m_ + 0.4505937099 * s_;
    const b2 = 0.0259040371 * l_ + 0.7827717662 * m_ - 0.8086757660 * s_;
    const C = Math.hypot(a, b2);
    let h = Math.atan2(b2, a) * (180 / Math.PI);
    if (h < 0) h += 360;
    return [C, h];
  }

  function oklchInGamut(tone, C, hDeg) {
    const L = Math.max(0, Math.min(1, tone / 100));
    const rad = hDeg * (Math.PI / 180);
    const a = C * Math.cos(rad), b = C * Math.sin(rad);
    const l = Math.pow(L + 0.3963377774 * a + 0.2158037573 * b, 3);
    const m = Math.pow(L - 0.1055613458 * a - 0.0638541728 * b, 3);
    const s = Math.pow(L - 0.0894841775 * a - 1.2914855480 * b, 3);
    const lr = +4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s;
    const lg = -1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s;
    const lb = -0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s;
    const ok = lr >= -0.0005 && lr <= 1.0005 && lg >= -0.0005 && lg <= 1.0005 && lb >= -0.0005 && lb <= 1.0005;
    return [ok, lr, lg, lb];
  }

  function tonalHex(hue, chroma, tone) {
    if (tone <= 0) return '#000000';
    if (tone >= 100) return '#ffffff';
    let [ok, lr, lg, lb] = oklchInGamut(tone, chroma, hue);
    if (ok) return toHex(linearToSrgb(lr), linearToSrgb(lg), linearToSrgb(lb));
    let lo = 0, hi = chroma;
    let br = tone / 100, bg = br, bb = br;
    for (let i = 0; i < 16; i++) {
      const mid = (lo + hi) * 0.5;
      const probe = oklchInGamut(tone, mid, hue);
      if (probe[0]) { lo = mid; br = probe[1]; bg = probe[2]; bb = probe[3]; }
      else hi = mid;
    }
    return toHex(linearToSrgb(br), linearToSrgb(bg), linearToSrgb(bb));
  }

  function normalizeSeedId(seedId) {
    if (seedId === 'codex') return 'iris';
    if (seedId === 'claude') return 'terracotta';
    if (seedId === 'wechat') return 'jade';
    return seedId || 'system';
  }

  function applyDynamicTheme() {
    const dark = appState.themeMode === 'dark' ? true : (appState.themeMode === 'light' ? false : !!appState.sysDark);
    const normSeed = normalizeSeedId(appState.seedId);
    const seedHex = SEEDS[normSeed] || appState.sysAccentHex || '#0067C0';
    const swSys = document.getElementById('swatch-system');
    if (swSys && appState.sysAccentHex) swSys.style.background = appState.sysAccentHex;

    const [r, g, b] = parseHex(seedHex);
    const [seedC, hue] = rgbToOklch(r, g, b);
    const pc = Math.max(0.11, Math.min(0.20, seedC > 0.03 ? seedC : 0.13));
    const sc = pc * 0.36, nc = 0.01, nvc = 0.02;

    const root = document.documentElement.style;
    const primary = tonalHex(hue, pc, dark ? 80 : 44);
    primaryHexForCanvas = tonalHex(hue, pc, 76);

    root.setProperty('--md-primary', primary);
    root.setProperty('--md-on-primary', tonalHex(hue, pc, dark ? 16 : 100));
    root.setProperty('--md-primary-container', tonalHex(hue, pc, dark ? 26 : 92));
    root.setProperty('--md-on-primary-container', tonalHex(hue, pc, dark ? 92 : 14));
    root.setProperty('--md-secondary', tonalHex(hue, sc, dark ? 80 : 42));
    root.setProperty('--md-secondary-container', tonalHex(hue, sc, dark ? 25 : 91));
    root.setProperty('--md-on-secondary-container', tonalHex(hue, sc, dark ? 92 : 15));
    root.setProperty('--md-surface', tonalHex(hue, nc, dark ? 15 : 97));
    root.setProperty('--md-surface-low', tonalHex(hue, nc, dark ? 11 : 95));
    root.setProperty('--md-surface-container', tonalHex(hue, nc, dark ? 13 : 93));
    root.setProperty('--md-surface-high', tonalHex(hue, nc, dark ? 23 : 90));
    root.setProperty('--md-surface-highest', tonalHex(hue, nc, dark ? 28 : 86));
    root.setProperty('--md-card-bg', tonalHex(hue, nc, dark ? 19 : 100));
    root.setProperty('--md-card-shadow', dark
      ? '0 2px 10px rgba(0, 0, 0, 0.24), 0 0 0 1px rgba(255, 255, 255, 0.06)'
      : '0 1px 3px rgba(15, 23, 42, 0.035), 0 0 0 1px rgba(15, 23, 42, 0.04)');
    root.setProperty('--md-glider-bg', dark ? tonalHex(hue, sc, 26) : '#ffffff');
    root.setProperty('--md-glider-shadow', dark
      ? '0 2px 8px rgba(0, 0, 0, 0.32), 0 0 0 1px rgba(255, 255, 255, 0.09)'
      : '0 2px 6px rgba(15, 23, 42, 0.07), 0 0 0 1px rgba(15, 23, 42, 0.05)');
    root.setProperty('--md-on-surface', tonalHex(hue, nc, dark ? 93 : 12));
    root.setProperty('--md-on-surface-variant', tonalHex(hue, nvc, dark ? 72 : 42));
    root.setProperty('--md-outline', tonalHex(hue, nvc, dark ? 54 : 56));
    root.setProperty('--md-outline-variant', dark ? 'rgba(255, 255, 255, 0.07)' : 'rgba(15, 23, 42, 0.07)');
    root.setProperty('--md-success', dark ? '#4ade80' : '#15803d');
    root.setProperty('--md-success-bg', dark ? 'rgba(74, 222, 128, 0.15)' : 'rgba(21, 128, 61, 0.11)');
    root.setProperty('--md-danger', dark ? '#fb7185' : '#be123c');
    root.setProperty('--md-danger-bg', dark ? 'rgba(251, 113, 133, 0.16)' : 'rgba(190, 18, 60, 0.10)');
  }

  function currentEffectiveMode() {
    if (isMac) return appState.effectiveMode === 'sys_mic' ? 'sys_mic' : 'wake_word';
    if (appState.autoModeByScreen) {
      return (appState.displayAwake && appState.sessionUnlocked) ? 'sys_mic' : 'wake_word';
    }
    return appState.manualMode === 'wake_word' ? 'wake_word' : 'sys_mic';
  }

  function selectSegment(seg) {
    if (!appState.supportsMic && seg !== 'wake_word') return;
    if (seg === 'auto') {
      appState.autoModeByScreen = true;
      appState.effectiveMode = currentEffectiveMode();
      sendHost({ cmd: 'set_toggle', key: 'autoModeByScreen', value: true });
    } else {
      const m = seg === 'wake_word' ? 'wake_word' : 'sys_mic';
      appState.autoModeByScreen = false;
      appState.manualMode = m;
      if (!isMac) appState.effectiveMode = m;
      sendHost({ cmd: 'select_work_mode', mode: m });
    }
    if (isFlyout) renderFlyout();
    else renderMain();
  }

  // ==================== NAVIGATION & INTERACTIONS ====================
  function switchNavTab(tabId) {
    document.querySelectorAll('.rail-item').forEach(btn => {
      btn.classList.toggle('active', btn.dataset.tab === tabId);
    });
    document.querySelectorAll('.page').forEach(p => {
      p.classList.toggle('active', p.id === 'page-' + tabId);
    });
    const stage = document.querySelector('.stage');
    if (stage) {
      stage.scrollTop = 0;
      stage.classList.toggle('stage-locked', tabId === 'rules');
    }
    if (tabId === 'cloud' && appState.hasApiKey && appState.supportsBalance) {
      sendHost({ cmd: 'refresh_balance', force: false });
    }
  }

  function bindMainEvents() {
    const dragBar = document.getElementById('titlebar-drag');
    dragBar.addEventListener('pointerdown', (e) => {
      if (isMac || e.button !== 0) return;
      if (e.target.closest('[data-no-drag="true"]') || e.target.closest('button')) return;
      sendHost({ cmd: 'window_drag' });
    });
    dragBar.addEventListener('dblclick', (e) => {
      if (isMac || e.target.closest('button')) return;
      sendHost({ cmd: 'window_max' });
    });

    document.getElementById('btn-win-min').onclick = () => sendHost({ cmd: 'window_min' });
    document.getElementById('btn-win-max').onclick = () => sendHost({ cmd: 'window_max' });
    document.getElementById('btn-win-close').onclick = () => sendHost({ cmd: 'window_close' });

    document.querySelectorAll('.rail-item').forEach(btn => {
      btn.onclick = () => switchNavTab(btn.dataset.tab);
    });

    document.querySelectorAll('.seg3-tab').forEach(tab => {
      tab.onclick = () => selectSegment(tab.dataset.seg);
    });

    document.getElementById('btn-service-toggle').onclick = () => {
      sendHost({ cmd: appState.running ? 'stop_service' : 'start_service' });
    };
    document.getElementById('btn-refresh-usb').onclick = () => sendHost({ cmd: 'discover_usb' });

    document.getElementById('sw-autostart').onchange = (e) => {
      sendHost({ cmd: 'set_toggle', key: 'autoStart', value: e.target.checked });
    };

    document.getElementById('btn-req-perm').onclick = () => sendHost({ cmd: 'request_notif_perm' });
    const btnProvMic = document.getElementById('btn-provision-mic');
    if (btnProvMic) btnProvMic.onclick = () => sendHost({ cmd: isMac ? 'install_mic_driver' : 'provision_mic_driver' });
    document.getElementById('btn-reg-msix').onclick = () => sendHost({ cmd: 'register_sparse_msix' });
    document.getElementById('btn-jump-rules').onclick = () => switchNavTab('rules');
    document.getElementById('btn-scan-now').onclick = (e) => {
      e.stopPropagation();
      sendHost({ cmd: 'scan_notifs' });
    };

    const toggleSourcesDrawer = () => {
      sourcesExpanded = !sourcesExpanded;
      renderMain();
    };
    document.getElementById('sources-strip-head').onclick = () => toggleSourcesDrawer();
    document.getElementById('btn-toggle-sources').onclick = (e) => {
      e.stopPropagation();
      toggleSourcesDrawer();
    };

    const ruleInput = document.getElementById('input-new-rule');
    const submitRule = () => {
      const text = ruleInput.value.trim();
      if (!text) return;
      ruleInput.value = '';
      sendHost({ cmd: 'add_rule', text });
    };
    document.getElementById('btn-add-rule').onclick = submitRule;
    ruleInput.addEventListener('keydown', (e) => { if (e.key === 'Enter') submitRule(); });

    document.getElementById('btn-save-cred').onclick = () => {
      const apiKey = document.getElementById('input-api-key').value.trim();
      const pairing = document.getElementById('input-pairing').value.trim();
      sendHost({ cmd: 'save_credentials', apiKey, pairing });
      document.getElementById('input-api-key').value = '';
      document.getElementById('input-pairing').value = '';
    };
    document.getElementById('btn-refresh-balance').onclick = () => {
      sendHost({ cmd: 'refresh_balance', force: true });
    };

    document.querySelectorAll('[data-theme-mode]').forEach(btn => {
      btn.onclick = () => {
        appState.themeMode = btn.dataset.themeMode;
        applyDynamicTheme();
        renderMain();
        sendHost({ cmd: 'set_theme', themeMode: appState.themeMode, seedId: appState.seedId });
      };
    });
    document.querySelectorAll('[data-seed]').forEach(btn => {
      btn.onclick = () => {
        appState.seedId = btn.dataset.seed;
        applyDynamicTheme();
        renderMain();
        sendHost({ cmd: 'set_theme', themeMode: appState.themeMode, seedId: appState.seedId });
      };
    });

    document.getElementById('btn-trim-mem').onclick = () => sendHost({ cmd: 'trim_memory' });
  }

  function bindFlyoutEvents() {
    document.getElementById('flyout-btn-toggle').onclick = () => {
      sendHost({ cmd: appState.running ? 'stop_service' : 'start_service' });
    };
    document.querySelectorAll('.flyout-mode-btn').forEach(btn => {
      btn.onclick = () => selectSegment(btn.dataset.seg);
    });
    document.getElementById('flyout-btn-open').onclick = () => sendHost({ cmd: 'open_settings' });
    document.getElementById('flyout-btn-quit').onclick = () => sendHost({ cmd: 'exit_app' });
  }

  // ==================== RENDERING ====================
  function renderMain() {
    const hasUsb = appState.usbPorts && appState.usbPorts.length > 0;
    const portStr = hasUsb ? appState.usbPorts.join(', ') : '';
    const hdrPill = document.getElementById('hdr-conn-pill');
    const devSub = document.getElementById('device-subline');

    if (appState.running) {
      hdrPill.textContent = portStr ? ('已连接 · ' + portStr) : '运行中';
      hdrPill.className = 'conn-pill online';
      devSub.textContent = appState.paired
        ? '服务运行中 · 已配对语音与云端通知筛选'
        : '服务运行中 · 麦克风与圆屏通知已就绪';
    } else if (hasUsb) {
      hdrPill.textContent = '已就绪 · ' + portStr;
      hdrPill.className = 'conn-pill standby';
      devSub.textContent = appState.hasApiKey
        ? '已识别圆屏串口，点击右侧「启动服务」即可连接'
        : isMac
          ? '可直接启动本地服务；语音助手和通知筛选需要 DeepSeek 密钥'
          : '已识别圆屏串口，请先在「云端配对」保存密钥后启动';
    } else {
      hdrPill.textContent = '未连接';
      hdrPill.className = 'conn-pill offline';
      devSub.textContent = '请通过 USB 数据线接入圆屏设备';
    }

    const btnSvc = document.getElementById('btn-service-toggle');
    btnSvc.disabled = !!appState.stopping || !!appState.discovering;
    btnSvc.className = appState.running ? 'btn btn-tonal btn-primary-ctl' : 'btn btn-filled btn-primary-ctl';
    btnSvc.innerHTML = appState.running
      ? '<svg width="12" height="12" viewBox="0 0 24 24" fill="currentColor"><rect x="6" y="6" width="12" height="12" rx="2"/></svg><span>停止服务</span>'
      : '<svg width="14" height="14" viewBox="0 0 24 24" fill="currentColor"><path d="M8 5v14l11-7z"/></svg><span>启动服务</span>';

    const btnRef = document.getElementById('btn-refresh-usb');
    btnRef.disabled = !!appState.running || !!appState.discovering;
    btnRef.classList.toggle('hidden', !!appState.running);

    // 3-Segment Mode Selector
    const eff = currentEffectiveMode();
    const isWake = (eff === 'wake_word');
    const activeSeg = appState.autoModeByScreen ? 'auto' : (isMac ? appState.manualMode : (isWake ? 'wake_word' : 'sys_mic'));
    const glider = document.getElementById('mode-glider');
    glider.className = 'seg3-glider' + (activeSeg === 'sys_mic' ? ' pos-1' : (activeSeg === 'wake_word' ? ' pos-2' : ''));

    document.getElementById('seg-mode-auto').classList.toggle('active', activeSeg === 'auto');
    document.getElementById('seg-mode-sysmic').classList.toggle('active', activeSeg === 'sys_mic');
    const wakeSegment = document.getElementById('seg-mode-wake');
    wakeSegment.classList.toggle('active', activeSeg === 'wake_word');
    if (isMac) {
      wakeSegment.querySelector('.seg3-sub').textContent = appState.hasApiKey
        ? '常驻语音唤醒 · 通知独立设置'
        : '语音助手需配置 DeepSeek 密钥';
      document.querySelector('#seg-mode-auto .seg3-sub').textContent = '亮屏解锁直通 · 息屏锁屏唤醒';
      const device = appState.micEndpoint || appState.micDevice || 'iScreen 麦克风';
      document.querySelector('#seg-mode-sysmic .seg3-sub').textContent = '解锁时直通 ' + device;
    }

    document.getElementById('live-mode-tag').textContent = isWake ? '当前生效：小智语音唤醒' : '当前生效：电脑麦克风';

    // Single concise status line under 3-segment bar
    const sDot = document.getElementById('mode-status-dot');
    const sTxt = document.getElementById('mode-status-text');
    const btnProv = document.getElementById('btn-provision-mic');
    document.getElementById('seg-mode-auto').disabled = !appState.supportsMic;
    document.getElementById('seg-mode-sysmic').disabled = !appState.supportsMic;
    if (isMac) {
      const hasNativeMic = [appState.micDevice, appState.micEndpoint].includes('iScreen 麦克风');
      const driverInstalled = !!appState.micDriverInstalled;
      const driverBusy = !!appState.micProvisioning;
      if (btnProv) {
        btnProv.textContent = driverBusy ? '正在安装…' : '自动启用驱动';
        const shouldShow = !!appState.micDriverBundled && (driverBusy || !hasNativeMic);
        btnProv.classList.toggle('hidden', !shouldShow);
        btnProv.disabled = driverBusy;
      }
      sDot.className = 'mode-status-dot ' + (appState.supportsMic && !driverBusy ? 'ok' : 'warn');
      if (driverBusy) {
        sTxt.textContent = '正在安装内置虚拟麦克风驱动，请在系统管理员授权框中确认…';
      } else if (!appState.supportsMic) {
        if (driverInstalled) {
          sTxt.textContent = '驱动已安装，但 Core Audio 尚未列出「iScreen 麦克风」；可重启电脑或重新安装驱动。';
        } else if (appState.micDriverMessage) {
          sTxt.textContent = appState.micDriverMessage;
        } else {
          sTxt.textContent = 'Core Audio 未检测到 iScreen 麦克风；可启用随附驱动后使用直通。';
        }
      } else if (appState.micEndpoint && !isWake) {
        sTxt.textContent = appState.micCapturing
          ? `已接收圆屏音频；请在通话或录音应用内选择「${appState.micEndpoint}」。`
          : `已连接「${appState.micEndpoint}」，等待圆屏音频；系统默认音频设备未改变。`;
      } else if (activeSeg === 'wake_word') {
        sTxt.textContent = '已选择小智唤醒。';
      } else if (!appState.displayAwake || !appState.sessionUnlocked) {
        sTxt.textContent = '息屏或锁屏时暂停音频直通，并恢复小智唤醒。';
      } else if (!appState.running || !hasUsb) {
        sTxt.textContent = '等待后台启动和圆屏连接；连接前不会启用音频直通。';
      } else {
        sTxt.textContent = `等待圆屏麦克风和「${appState.micDevice || 'iScreen 麦克风'}」就绪；未就绪时保留小智唤醒。`;
      }
    } else if (isWake) {
      sDot.className = 'mode-status-dot ok';
      sTxt.textContent = appState.autoModeByScreen
        ? '检测到屏幕关闭或锁屏，已自动释放电脑麦克风并启用「小智同学」离线唤醒'
        : '已释放电脑麦克风占用，随时对圆屏喊「小智同学」即可开始对话';
      if (btnProv) btnProv.classList.add('hidden');
    } else if (appState.micProvisioning) {
      sDot.className = 'mode-status-dot warn';
      sTxt.textContent = '正在自动安装内置 iScreen Microphone 驱动，请在系统管理员授权框中点击「是」…';
      if (btnProv) btnProv.classList.add('hidden');
    } else if (appState.micEndpoint) {
      sDot.className = 'mode-status-dot ok';
      sTxt.textContent = '内置系统麦克风已就绪：' + appState.micEndpoint + (appState.micCapturing ? '（正在录音输入）' : '（插上即用 · 不影响默认扬声器）');
      if (btnProv) btnProv.classList.add('hidden');
    } else if (appState.micDriverReady) {
      sDot.className = 'mode-status-dot ok';
      sTxt.textContent = hasUsb
        ? '内置麦克风服务已就绪，正在挂载 iScreen Microphone…'
        : '内置麦克风驱动已就绪 · 插入 USB 圆屏后自动挂载 iScreen Microphone';
      if (btnProv) btnProv.classList.add('hidden');
    } else {
      sDot.className = 'mode-status-dot warn';
      sTxt.textContent = '首次使用将由软件自动注册内置 iScreen Microphone 驱动，无需额外下载安装任何第三方软件';
      if (btnProv) btnProv.classList.remove('hidden');
    }

    // Preferences & Adaptive Permission Row
    const autoStart = document.getElementById('sw-autostart');
    autoStart.checked = !!appState.autoStart;
    autoStart.disabled = !appState.supportsAutoStart;
    if (isMac) {
      autoStart.closest('.list-setting-row').querySelector('.setting-title').textContent = '登录时启动';
      autoStart.closest('.list-setting-row').querySelector('.setting-desc').textContent = appState.autoStartDetail || '正在检查 macOS 登录项…';
    }
    document.getElementById('btn-reg-msix').classList.toggle('hidden', isMac);
    document.getElementById('btn-trim-mem').classList.toggle('hidden', !appState.supportsMemoryTrim);

    const permAllowed = String(appState.notifPermStatus).toLowerCase() === 'allowed';
    const permChip = document.getElementById('perm-chip');
    permChip.textContent = !appState.supportsNotifications ? '暂不支持' : (permAllowed ? '已授权' : '待授权');
    permChip.className = permAllowed ? 'status-chip ok' : 'status-chip';

    const appCnt = (appState.discoveredApps || []).length;
    document.getElementById('perm-detail-text').textContent = !appState.supportsNotifications
      ? 'macOS 版尚未接入系统通知中心。'
      : permAllowed
        ? (appCnt > 0 ? ('已自动提取并适配 ' + appCnt + ' 个通知来源应用的点阵图标') : '权限已就绪，收到系统通知时自动提取应用图标')
        : '开启系统通知访问后，即可自动提取任意软件图标并在圆屏展示点阵提醒';
    const reqPerm = document.getElementById('btn-req-perm');
    reqPerm.classList.toggle('hidden', permAllowed || !appState.supportsNotifications);
    if (isMac && appState.supportsNotifications) {
      reqPerm.textContent = '辅助功能授权';
      document.getElementById('perm-detail-text').textContent = !permAllowed
        ? '请在 macOS「隐私与安全性 → 辅助功能」勾选 iScreen；授权后应用会自动重启以生效。'
        : !appState.displayAwake
          ? '屏幕已休眠，唤醒后会恢复读取通知中心。'
          : !appState.sessionUnlocked
            ? '屏幕已锁定，解锁后会恢复读取通知中心。'
            : appState.notificationReadError
              ? '当前无法读取通知中心，请确认通知横幅可见。'
              : !appState.hasApiKey
                ? '已读取通知用于预览；配置 DeepSeek 密钥后会参与云端筛选。'
                : '解锁且圆屏已连接时，新通知的预览会发送给 DeepSeek 筛选。';
    }

    // Discovered Apps (Collapsible Single-Line Icon Strip + Full-Height Drawer)
    const disSet = new Set((appState.disabledSources || []).map(s => String(s).toLowerCase()));
    const bentoLeft = document.getElementById('rules-bento-left');
    const drawerBody = document.getElementById('apps-drawer-body');
    const btnScanNow = document.getElementById('btn-scan-now');
    const btnToggleSrc = document.getElementById('btn-toggle-sources');
    const sourcesTitle = document.getElementById('sources-title');
    const avatarStack = document.getElementById('sources-avatar-stack');
    const appsGrid = document.getElementById('discovered-apps-grid');
    const appsHint = document.getElementById('apps-count-hint');

    if (bentoLeft) bentoLeft.classList.toggle('sources-expanded', sourcesExpanded);
    if (drawerBody) drawerBody.classList.toggle('hidden', !sourcesExpanded);
    if (btnScanNow) btnScanNow.classList.toggle('hidden', !sourcesExpanded || !appState.supportsNotifications
      || (isMac && !permAllowed));
    if (sourcesTitle) sourcesTitle.textContent = sourcesExpanded ? '通知来源应用' : '通知来源';
    if (btnToggleSrc) {
      btnToggleSrc.textContent = sourcesExpanded ? '收起 ▴' : '展开 ▾';
      btnToggleSrc.setAttribute('aria-expanded', sourcesExpanded ? 'true' : 'false');
    }

    if (avatarStack) avatarStack.innerHTML = '';
    appsGrid.innerHTML = '';
    const apps = appState.discoveredApps || [];
    if (apps.length === 0) {
      if (appsHint) appsHint.textContent = appState.supportsNotifications ? (isMac ? '等待可读通知' : '收到通知时自动提取') : '暂不支持';
      const empty = document.createElement('div');
      empty.className = 'inline-note';
      empty.textContent = !appState.supportsNotifications ? '当前平台无法读取通知中心。' : isMac
        ? '授权后，可读取的通知来源将在这里列出。'
        : '当任意软件发出系统通知时，将自动提取图标并在此列出。';
      appsGrid.appendChild(empty);
    } else {
      let enabledCount = 0;
      apps.forEach(a => {
        const k = String(a.key || a.appName || '').toLowerCase();
        if (!disSet.has(k)) enabledCount++;
      });
      if (appsHint) {
        appsHint.textContent = sourcesExpanded
          ? ('已启用 ' + enabledCount + '/' + apps.length)
          : (enabledCount + '/' + apps.length + ' 已启用');
      }

      if (avatarStack) {
        const maxMini = 5;
        apps.slice(0, maxMini).forEach(app => {
          const keyLow = String(app.key || app.appName || '').toLowerCase();
          const enabled = !disSet.has(keyLow);
          if (app.iconDataUrl) {
            const mImg = document.createElement('img');
            mImg.className = 'mini-app-icon' + (enabled ? '' : ' muted');
            mImg.src = app.iconDataUrl;
            mImg.alt = '';
            mImg.title = (app.appName || app.key) + (enabled ? '（已启用）' : '（已屏蔽）');
            avatarStack.appendChild(mImg);
          } else {
            const fb = document.createElement('span');
            fb.className = 'mini-app-fallback' + (enabled ? '' : ' muted');
            fb.style.background = app.accentHex || primaryHexForCanvas;
            fb.textContent = String(app.appName || app.key || '?').trim().charAt(0).toUpperCase();
            fb.title = (app.appName || app.key) + (enabled ? '（已启用）' : '（已屏蔽）');
            avatarStack.appendChild(fb);
          }
        });
        if (apps.length > maxMini) {
          const more = document.createElement('span');
          more.className = 'mini-app-more';
          more.textContent = '+' + (apps.length - maxMini);
          avatarStack.appendChild(more);
        }
      }

      apps.forEach(app => {
        const keyLow = String(app.key || app.appName || '').toLowerCase();
        const enabled = !disSet.has(keyLow);
        const btn = document.createElement('button');
        btn.type = 'button';
        btn.className = 'app-pill ' + (enabled ? 'enabled' : 'muted');

        if (app.iconDataUrl) {
          const img = document.createElement('img');
          img.className = 'app-pill-icon';
          img.src = app.iconDataUrl;
          img.alt = '';
          btn.appendChild(img);
        } else {
          const dot = document.createElement('span');
          dot.className = 'app-pill-dot';
          dot.style.background = app.accentHex || primaryHexForCanvas;
          btn.appendChild(dot);
        }

        const nameSpan = document.createElement('span');
        nameSpan.textContent = app.appName || app.key;
        const stSpan = document.createElement('span');
        stSpan.className = 'app-pill-state';
        stSpan.textContent = enabled ? '✓' : '已屏蔽';
        btn.append(nameSpan, stSpan);

        btn.onclick = () => {
          sendHost({ cmd: 'toggle_source', sourceId: keyLow, enabled: !enabled });
        };
        appsGrid.appendChild(btn);
      });
    }

    // Rules
    if (!appState.supportsNotifications) document.getElementById('rule-detail').textContent = '可编辑规则；macOS 暂不会应用到系统通知';
    document.getElementById('rule-ver-badge').textContent = 'v' + (appState.ruleVersion || 1);
    const rulesHost = document.getElementById('rules-list');
    rulesHost.innerHTML = '';
    (appState.rules || []).forEach(r => {
      const row = document.createElement('div');
      row.className = 'rule-item' + (r.enabled ? '' : ' off');
      const sw = document.createElement('label');
      sw.className = 'm3-switch sm';
      const inp = document.createElement('input');
      inp.type = 'checkbox';
      inp.checked = !!r.enabled;
      inp.onchange = () => sendHost({ cmd: 'toggle_rule', id: r.id, enabled: inp.checked });
      const slider = document.createElement('span');
      slider.className = 'm3-slider';
      sw.append(inp, slider);

      const txt = document.createElement('div');
      txt.className = 'rule-text';
      txt.textContent = r.text;

      const del = document.createElement('button');
      del.type = 'button';
      del.className = 'rule-del';
      del.title = '删除此规则';
      del.setAttribute('aria-label', '删除此规则');
      del.textContent = '×';
      del.onclick = () => sendHost({ cmd: 'delete_rule', id: r.id });

      row.append(sw, txt, del);
      rulesHost.appendChild(row);
    });

    // Recent Activity Stream (Right Bento Column)
    document.getElementById('live-notif-count').textContent = String((appState.liveNotifs || []).length);
    const actHost = document.getElementById('list-recent-activity');
    actHost.innerHTML = '';

    function buildFeedCard(iconUrl, appLabel, titleText, subText, badgeText, isHit) {
      const card = document.createElement('div');
      card.className = 'feed-card';

      const head = document.createElement('div');
      head.className = 'feed-head';

      const appWrap = document.createElement('div');
      appWrap.className = 'feed-app';
      if (iconUrl) {
        const img = document.createElement('img');
        img.className = 'list-row-icon';
        img.src = iconUrl;
        img.alt = '';
        appWrap.appendChild(img);
      }
      const appNameEl = document.createElement('span');
      appNameEl.textContent = appLabel || '系统应用';
      appWrap.appendChild(appNameEl);

      const tag = document.createElement('span');
      tag.className = isHit ? 'tag-hit' : 'tag-skip';
      tag.textContent = badgeText;
      head.append(appWrap, tag);

      const titleEl = document.createElement('div');
      titleEl.className = 'feed-title';
      titleEl.textContent = titleText || '(无标题)';
      card.append(head, titleEl);

      if (subText) {
        const subEl = document.createElement('div');
        subEl.className = 'feed-sub';
        subEl.textContent = subText;
        card.appendChild(subEl);
      }
      return card;
    }

    const records = appState.recentRecords || [];
    if (records.length > 0) {
      records.forEach(rec => {
        actHost.appendChild(buildFeedCard(
          rec.iconDataUrl,
          rec.app || '应用',
          rec.title || rec.app || '',
          rec.reason || '',
          rec.local ? '已记录' : !rec.matched ? '已过滤' : !isMac || rec.delivery === 'displayed' ? '已上屏'
            : rec.delivery === 'dropped' ? '圆屏未显示' : rec.delivery === 'cancelled' ? '未确认 · 已停止等待' : '等待圆屏确认',
          !!rec.matched && (!isMac || rec.delivery === 'displayed')
        ));
      });
    } else if (appState.liveNotifs && appState.liveNotifs.length > 0) {
      appState.liveNotifs.slice(0, 16).forEach(it => {
        actHost.appendChild(buildFeedCard(
          it.iconDataUrl,
          it.app_name || '应用',
          it.title || '(无标题)',
          it.body || it.subtitle || '',
          isMac ? '已读取' : '已去重',
          false
        ));
      });
    } else {
      const empty = document.createElement('div');
      empty.className = 'list-empty';
      empty.textContent = appState.supportsNotifications ? '等待新系统通知到达' : 'macOS 版暂不支持通知转发';
      actHost.appendChild(empty);
    }

    // Cloud & Theme
    if (isMac) {
      document.getElementById('credentials-detail').textContent = 'DeepSeek 密钥保存在 macOS 钥匙串，用于余额查询、语音及通知筛选。';
      document.getElementById('pairing-label').textContent = 'BaoCode 一次性配对链接（选填，用于语音助手）';
    }
    document.getElementById('saved-key-pill').classList.toggle('hidden', !appState.hasApiKey);
    document.getElementById('input-api-key').placeholder = appState.hasApiKey
      ? '••••••••••••••••••••（已保存，留空保持不变）'
      : 'sk-...';

    const pairedChip = document.getElementById('paired-badge');
    pairedChip.textContent = appState.paired ? 'BaoCode 已配对' : '未配对语音';
    pairedChip.className = appState.paired ? 'status-chip ok' : 'status-chip';
    document.getElementById('cloud-diag-text').textContent = appState.voiceMetrics || '';

    // DeepSeek Balance
    const balChip = document.getElementById('ds-balance-chip');
    const balAmt = document.getElementById('ds-balance-amount');
    const balUpd = document.getElementById('ds-balance-updated');
    const balDet = document.getElementById('ds-balance-detail');
    const btnBal = document.getElementById('btn-refresh-balance');
    const bStat = !appState.hasApiKey ? 'unconfigured' : (appState.dsBalanceStatus || 'idle');
    if (!appState.supportsBalance) {
      balChip.textContent = '暂不支持';
      balChip.className = 'status-chip';
      balAmt.textContent = '--';
      balUpd.textContent = '';
      balDet.textContent = 'macOS 版暂未提供余额查询。';
      btnBal.disabled = true;
    } else if (bStat === 'unconfigured') {
      balChip.textContent = '未配置';
      balChip.className = 'status-chip';
      balAmt.textContent = '--';
      balUpd.textContent = '';
      balDet.textContent = '填写并保存 DeepSeek API Key 后将自动查询剩余余额';
      btnBal.disabled = true;
      btnBal.textContent = '刷新余额';
    } else if (bStat === 'loading') {
      balChip.textContent = '查询中…';
      balChip.className = 'status-chip';
      balAmt.textContent = appState.dsBalanceDisplay || '--';
      balUpd.textContent = appState.dsBalanceUpdatedAt ? ('上次更新 ' + appState.dsBalanceUpdatedAt) : '';
      balDet.textContent = appState.dsBalanceDetail || '正在向 DeepSeek 查询账户余额…';
      btnBal.disabled = true;
      btnBal.textContent = '查询中…';
    } else if (bStat === 'ok') {
      balChip.textContent = '余额可用';
      balChip.className = 'status-chip ok';
      balAmt.textContent = appState.dsBalanceDisplay || '--';
      balUpd.textContent = appState.dsBalanceUpdatedAt ? ('更新于 ' + appState.dsBalanceUpdatedAt) : '';
      balDet.textContent = appState.dsBalanceDetail || 'DeepSeek 账户状态正常';
      btnBal.disabled = false;
      btnBal.textContent = '刷新余额';
    } else if (bStat === 'empty') {
      balChip.textContent = '余额不足';
      balChip.className = 'status-chip danger';
      balAmt.textContent = appState.dsBalanceDisplay || '¥0.00';
      balUpd.textContent = appState.dsBalanceUpdatedAt ? ('更新于 ' + appState.dsBalanceUpdatedAt) : '';
      balDet.textContent = appState.dsBalanceDetail || '当前账户无可用余额，请先充值';
      btnBal.disabled = false;
      btnBal.textContent = '刷新余额';
    } else if (bStat === 'error') {
      balChip.textContent = '查询失败';
      balChip.className = 'status-chip danger';
      balAmt.textContent = appState.dsBalanceDisplay || '--';
      balUpd.textContent = appState.dsBalanceUpdatedAt ? ('上次更新 ' + appState.dsBalanceUpdatedAt) : '';
      balDet.textContent = appState.dsBalanceDetail || '无法获取余额，请稍后重试';
      btnBal.disabled = false;
      btnBal.textContent = '重试';
    } else {
      balChip.textContent = '待查询';
      balChip.className = 'status-chip';
      balAmt.textContent = appState.dsBalanceDisplay || '--';
      balUpd.textContent = '';
      balDet.textContent = '点击右侧按钮查询 DeepSeek 当前可用余额';
      btnBal.disabled = false;
      btnBal.textContent = '查询余额';
    }

    const normSeed = normalizeSeedId(appState.seedId);
    document.querySelectorAll('[data-theme-mode]').forEach(btn => {
      btn.classList.toggle('active', btn.dataset.themeMode === appState.themeMode);
    });
    document.querySelectorAll('[data-seed]').forEach(btn => {
      btn.classList.toggle('active', btn.dataset.seed === normSeed);
    });
    document.getElementById('memory-info-text').textContent = appState.memoryInfo || '';
  }

  function renderFlyout() {
    const eff = currentEffectiveMode();
    const isWake = (eff === 'wake_word');
    const activeSeg = appState.autoModeByScreen ? 'auto' : (isMac ? appState.manualMode : (isWake ? 'wake_word' : 'sys_mic'));

    document.getElementById('flyout-dot').className = appState.running ? 'flyout-dot online' : 'flyout-dot';
    const modeTitle = !appState.running ? '未启动' : (isWake ? '小智唤醒中' : '电脑麦克风');
    document.getElementById('flyout-title').textContent = 'iScreen · ' + modeTitle;
    document.getElementById('flyout-sub').textContent = (appState.usbPorts && appState.usbPorts.length)
      ? ('USB · ' + appState.usbPorts.join(', '))
      : '等待连接圆屏';

    const btn = document.getElementById('flyout-btn-toggle');
    btn.disabled = !!appState.stopping || !!appState.discovering;
    btn.textContent = appState.running ? '停止' : '启动';
    btn.className = appState.running ? 'btn btn-tonal flyout-run-btn' : 'btn btn-filled flyout-run-btn';

    document.getElementById('flyout-seg-auto').disabled = !appState.supportsMic;
    document.getElementById('flyout-seg-sysmic').disabled = !appState.supportsMic;
    document.getElementById('flyout-seg-auto').classList.toggle('active', activeSeg === 'auto');
    document.getElementById('flyout-seg-sysmic').classList.toggle('active', activeSeg === 'sys_mic');
    document.getElementById('flyout-seg-wake').classList.toggle('active', activeSeg === 'wake_word');

    const list = document.getElementById('flyout-recent-list');
    list.innerHTML = '';
    const hits = appState.recentHits && appState.recentHits.length
      ? appState.recentHits.slice(0, 4)
      : [appState.supportsNotifications ? '等待新通知到达…' : 'macOS 版暂不支持通知转发'];
    hits.forEach(line => {
      const div = document.createElement('div');
      div.className = 'flyout-recent-item';
      div.textContent = line;
      list.appendChild(div);
    });
    fitFlyoutHeight();
  }

  function fitFlyoutHeight() {
    if (!isFlyout) return;
    const shell = document.getElementById('app-flyout');
    if (!shell) return;
    requestAnimationFrame(() => {
      const cssHeight = shell.getBoundingClientRect().height;
      const dpr = window.devicePixelRatio || 1;
      const physicalHeight = Math.ceil(cssHeight * dpr);
      if (physicalHeight > 120) {
        sendHost({ cmd: 'fit_flyout_height', physicalHeight });
      }
    });
  }

  // ==================== 1.75" CIRCULAR AMOLED VISUALIZER ====================
  function startRoundVisualizer() {
    const canvas = document.getElementById('round-preview');
    if (!canvas) return;
    const ctx = canvas.getContext('2d');
    const cssSize = 74;

    function tick(now) {
      const dpr = window.devicePixelRatio || 1;
      const target = Math.round(cssSize * dpr);
      if (canvas.width !== target || canvas.height !== target) {
        canvas.width = target;
        canvas.height = target;
      }
      ctx.save();
      ctx.scale(dpr, dpr);
      ctx.clearRect(0, 0, cssSize, cssSize);

      const cx = cssSize / 2, cy = cssSize / 2, r = cssSize / 2 - 1.5;
      ctx.beginPath();
      ctx.arc(cx, cy, r, 0, Math.PI * 2);
      ctx.clip();

      ctx.fillStyle = '#06070a';
      ctx.fillRect(0, 0, cssSize, cssSize);

      const t = now * 0.002;
      const eff = currentEffectiveMode();
      const step = 5.4;
      ctx.fillStyle = eff === 'wake_word' ? '#38bdf8' : primaryHexForCanvas;
      for (let y = 7; y < cssSize - 7; y += step) {
        for (let x = 7; x < cssSize - 7; x += step) {
          const dx = x - cx, dy = y - cy;
          const dist = Math.hypot(dx, dy);
          if (dist > r - 4) continue;
          const wave = eff === 'wake_word'
            ? Math.sin(dist * 0.3 - t * 2.1)
            : Math.sin(dist * 0.24 - t * 1.45 + Math.atan2(dy, dx) * 2);
          const rad = Math.max(0.4, (wave * 0.5 + 0.55) * 1.45);
          ctx.globalAlpha = 0.24 + 0.66 * (wave * 0.5 + 0.5);
          ctx.beginPath();
          ctx.arc(x, y, rad, 0, Math.PI * 2);
          ctx.fill();
        }
      }
      ctx.globalAlpha = 1;

      ctx.restore();
      requestAnimationFrame(tick);
    }
    requestAnimationFrame(tick);
  }

  // ==================== BOOTSTRAP ====================
  if (isFlyout) {
    document.body.classList.add('flyout-mode');
    document.getElementById('app-flyout').classList.remove('hidden');
    bindFlyoutEvents();
    applyDynamicTheme();
    renderFlyout();
  } else {
    document.getElementById('app-main').classList.remove('hidden');
    bindMainEvents();
    applyDynamicTheme();
    renderMain();
    setTimeout(fitWindowToHomeOnce, 120);
    startRoundVisualizer();
  }

  function receiveHost(msg) {
    if (typeof msg === 'string') {
      try { msg = JSON.parse(msg); } catch { return; }
    }
    if (!msg) return;
    if (msg.type === 'tab' && !isFlyout) {
      switchNavTab(msg.tab);
    } else if (msg.type === 'state' && msg.state) {
      appState = Object.assign({}, appState, msg.state);
      applyDynamicTheme();
      if (isFlyout) renderFlyout();
      else {
        renderMain();
        fitWindowToHomeOnce();
      }
    }
  }

  if (windowsHost) windowsHost.addEventListener('message', ev => receiveHost(ev.data));
  if (macHost) window.iScreenReceive = receiveHost;
  if (windowsHost || macHost) sendHost({ cmd: 'ui_ready', view: isFlyout ? 'flyout' : 'main' });
})();
