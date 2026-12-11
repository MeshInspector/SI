const seek = document.getElementById("seek");
const playBtn = document.getElementById("playBtn");
const beforeAfterToggle = document.querySelector(".toggle");
const numberOfAligners = document.querySelector(".number-of-aligners");
const patientViewerContainer = document.querySelector(".patient-viewer-container");
const AVAILABLE_PROCESSORS = Object.freeze({
  animation: "AnimationProcessor",
  initialFinal: "InitialFinalProcessor",
  predefinedView: "PredefinedViewProcessor",
});
const PROCESSOR_ACTIONS = Object.freeze({
  animation: Object.freeze({
    play: "Play",
    stop: "Stop",
    setPos: "SetPos",
  }),
  initialFinal: Object.freeze({
    on: "On",
    off: "Off",
  }),
  predefinedView: Object.freeze({
    top: "Top",
    bottom: "Bottom",
    front: "Front",
    back: "Back",
    right: "Right",
    left: "Left",
    chinUp: "ChinUp",
  }),
});

function render() {
  if (!seek) {
    return;
  }
  const v = seek.value;
  seek.style.setProperty("--progress", `${v}%`);
}

render();

// Controls stay disabled until case is opened: opening overrides view and mode chosen earlier
let isAppReady = false;
let isCaseOpened = false;

function setControlsEnabled(isEnabled) {
  const controls = [
    beforeAfterToggle,
    playBtn,
    seek,
    ...document.querySelectorAll(".view-selector .view-button"),
  ];
  // pill of toggle is dimmed as one piece and tells why
  const titled = [...controls, document.querySelector(".header .before-after")];
  controls.forEach((control) => {
    if (control) {
      control.disabled = !isEnabled;
    }
  });
  titled.forEach((element) => {
    if (!element) {
      return;
    }
    if (isEnabled) {
      element.removeAttribute("title");
    } else {
      element.title = "Available when the case is loaded";
    }
  });
  patientViewerContainer?.classList.toggle("controls-disabled", !isEnabled);
}

// app-ready comes after failed opening too, so case is asked from wasm; that also means handlers are bound
function refreshControlsEnabled() {
  setControlsEnabled(isAppReady && isCaseOpened);
}

// Event is raised from inside wasm frame, so wasm is asked after it, once bridge is there; lost answer is asked for once more
function syncCaseOpenedLater(attempt) {
  setTimeout(async () => {
    const bridge = await window.patientViewerWasmReady?.catch(() => null);
    if (!bridge) {
      return;
    }
    syncInitialFinalState(bridge).catch((error) => {
      console.error("[PatientViewer] initialFinal.sync on app ready failed:", error);
      if (attempt < 1) {
        syncCaseOpenedLater(attempt + 1);
      }
    });
  }, attempt ? 1000 : 0);
}

setControlsEnabled(false);
window.addEventListener(
  window.SmileInspectorWasmLoader?.readyEventName || "smileinspector:app-ready",
  () => {
    isAppReady = true;
    refreshControlsEnabled();
    syncCaseOpenedLater(0);
  },
  { once: true },
);

function clamp01(value) {
  return Math.min(1, Math.max(0, Number(value) || 0));
}

function getSeekNormalizedPosition() {
  if (!seek) {
    return 0;
  }
  const min = Number(seek.min || 0);
  const max = Number(seek.max || 100);
  const current = Number(seek.value || 0);
  const span = max - min;
  if (!Number.isFinite(span) || span <= 0) {
    return 0;
  }
  return clamp01((current - min) / span);
}

function setSeekNormalizedPosition(position) {
  if (!seek) {
    return;
  }
  const min = Number(seek.min || 0);
  const max = Number(seek.max || 100);
  const normalized = clamp01(position);
  const value = min + normalized * (max - min);
  seek.value = String(value);
  render();
}

function setPlayButtonState(isPlaying) {
  if (!playBtn) {
    return;
  }
  const value = Boolean(isPlaying);
  playBtn.classList.toggle("is-playing", value);
  playBtn.setAttribute("aria-pressed", value ? "true" : "false");
}

function setInitialFinalToggleState(isOn) {
  const value = Boolean(isOn);
  if (beforeAfterToggle) {
    beforeAfterToggle.checked = value;
  }
  if (patientViewerContainer) {
    patientViewerContainer.classList.toggle("split-view", value);
  }
}

function setNumberOfAlignersState(count) {
  if (numberOfAligners) {
    numberOfAligners.textContent = count ? count : "-";
  }
}

function setActiveViewButton(actionKey) {
  if (typeof actionKey !== "string" || !actionKey) {
    return;
  }
  const normalized = actionKey.toLowerCase();
  document
    .querySelectorAll(".view-selector .view-button[data-action-key]")
    .forEach((button) => {
      const isActive = button.dataset.actionKey === normalized;
      button.classList.toggle("active", isActive);
      button.setAttribute("aria-pressed", isActive ? "true" : "false");
    });
}

function withTimeout(promise, ms, label) {
  let timeoutId;
  const timeout = new Promise((_, reject) => {
    timeoutId = setTimeout(() => {
      reject(new Error(`${label} timeout after ${ms}ms`));
    }, ms);
  });

  return Promise.race([
    Promise.resolve(promise).finally(() => clearTimeout(timeoutId)),
    timeout,
  ]);
}

function waitRuntimeReady(moduleObj) {
  if (moduleObj.calledRun) {
    return Promise.resolve();
  }

  return new Promise((resolve) => {
    const prev = moduleObj.onRuntimeInitialized;
    moduleObj.onRuntimeInitialized = function () {
      try {
        if (typeof prev === "function") {
          prev();
        }
      } finally {
        resolve();
      }
    };
  });
}

function parseMaybeJson(value) {
  if (typeof value !== "string") {
    return value;
  }
  try {
    return JSON.parse(value);
  } catch (_) {
    return value;
  }
}

function uniqueStrings(values) {
  return [...new Set(values.map(String))];
}

function normalizeProcessorList(value) {
  if (Array.isArray(value)) {
    return uniqueStrings(value);
  }

  const parsed = parseMaybeJson(value);
  if (Array.isArray(parsed)) {
    return uniqueStrings(parsed);
  }

  if (parsed && Array.isArray(parsed.updated)) {
    return uniqueStrings(parsed.updated);
  }

  if (typeof value === "string" && value.trim()) {
    return [value.trim()];
  }

  return [];
}

function resolveAction(processorKey, actionKey) {
  const actions = PROCESSOR_ACTIONS[processorKey];
  if (!actions) {
    throw new Error(`Unknown processor key: ${processorKey}`);
  }

  const action = actions[actionKey];
  if (!action) {
    throw new Error(`Unknown action key: ${processorKey}.${actionKey}`);
  }

  return action;
}

async function runProcessorAction(bridge, processorKey, actionKey, payload = {}) {
  const action = resolveAction(processorKey, actionKey);
  const response = await bridge.action(processorKey, { Action: action, ...payload });

  if (!response || typeof response !== "object") {
    return response;
  }
  if (typeof response.status === "number" && response.status >= 400) {
    throw new Error(response.message || `Action failed: ${processorKey}.${actionKey}`);
  }
  return response;
}

async function syncAnimationState(bridge) {
  const state = await bridge.getState("animation");
  if (!state || typeof state !== "object") {
    return;
  }
  if (typeof state.Playing === "boolean") {
    setPlayButtonState(state.Playing);
  }
  if (typeof state.Position === "number") {
    setSeekNormalizedPosition(state.Position);
  }
}

async function syncInitialFinalState(bridge) {
  const state = await bridge.getState("initialFinal");
  if (!state || typeof state !== "object") {
    return;
  }
  // error answer, as of wasm not ready yet, says nothing of case: what page shows is kept
  if (typeof state.status === "number" && state.status >= 400) {
    const error = new Error(state.message || "initialFinal state is not given");
    error.status = state.status;
    throw error;
  }
  setInitialFinalToggleState(state.On);
  setNumberOfAlignersState(state.StagesCount);
  // wasm older than CaseOpened field: case with stages is opened one
  isCaseOpened = typeof state.CaseOpened === "boolean" ? state.CaseOpened : state.StagesCount > 0;
  refreshControlsEnabled();
}

function bindUiActions(bridge) {
  const runSafe = async (label, handler) => {
    try {
      await handler();
    } catch (error) {
      console.error(`[PatientViewer] ${label} failed:`, error);
    }
  };

  const seekActionRunner = (() => {
    let timerId = null;
    let queue = Promise.resolve();
    let seekSessionActive = false;
    let resumePlaybackAfterSeek = false;

    const enqueue = (label, task) => {
      queue = queue.then(task).catch((error) => {
        console.error(`[PatientViewer] ${label} failed:`, error);
      });
      return queue;
    };

    const beginSeekSession = async () => {
      if (seekSessionActive) {
        return;
      }

      seekSessionActive = true;
      resumePlaybackAfterSeek = false;

      const processorKey = playBtn?.dataset.processorKey || "animation";
      const isPlaying = Boolean(playBtn?.classList.contains("is-playing"));
      if (!isPlaying) {
        return;
      }

      const stopAction = playBtn?.dataset.actionOff || "stop";
      await runProcessorAction(bridge, processorKey, stopAction);
      setPlayButtonState(false);
      resumePlaybackAfterSeek = true;
    };

    const setPosition = async () => {
      await beginSeekSession();
      await runProcessorAction(
        bridge,
        seek?.dataset.processorKey || "animation",
        seek?.dataset.actionKey || "setPos",
        { Position: getSeekNormalizedPosition() }
      );
    };

    const finishSeekSession = async () => {
      await setPosition();

      if (seekSessionActive && resumePlaybackAfterSeek) {
        const processorKey = playBtn?.dataset.processorKey || "animation";
        const playAction = playBtn?.dataset.actionOn || "play";
        await runProcessorAction(bridge, processorKey, playAction);
        setPlayButtonState(true);
      }

      seekSessionActive = false;
      resumePlaybackAfterSeek = false;
    };

    const schedule = () => {
      if (!seek) {
        return;
      }
      if (timerId) {
        clearTimeout(timerId);
      }
      timerId = setTimeout(() => {
        timerId = null;
        void enqueue("animation.seek.setPos", setPosition);
      }, 80);
    };

    schedule.flushAndResume = () => {
      if (timerId) {
        clearTimeout(timerId);
        timerId = null;
      }
      void enqueue("animation.seek.finish", finishSeekSession);
    };

    schedule.begin = () => {
      void enqueue("animation.seek.begin", beginSeekSession);
    };

    return schedule;
  })();

  playBtn?.addEventListener("click", () => {
    void runSafe("animation.playToggle", async () => {
      const processorKey = playBtn.dataset.processorKey || "animation";
      const isPlaying = playBtn.classList.contains("is-playing");
      const actionKey = isPlaying
        ? playBtn.dataset.actionOff || "stop"
        : playBtn.dataset.actionOn || "play";

      playBtn.disabled = true;
      try {
        await runProcessorAction(bridge, processorKey, actionKey);
        setPlayButtonState(!isPlaying);
      } finally {
        refreshControlsEnabled();
      }
    });
  });

  beforeAfterToggle?.addEventListener("change", () => {
    void runSafe("initialFinal.toggle", async () => {
      const processorKey = beforeAfterToggle.dataset.processorKey || "initialFinal";
      const previousValue = !beforeAfterToggle.checked;
      const nextValue = beforeAfterToggle.checked;
      const actionKey = nextValue
        ? beforeAfterToggle.dataset.actionOn || "on"
        : beforeAfterToggle.dataset.actionOff || "off";

      try {
        await runProcessorAction(bridge, processorKey, actionKey);
        setInitialFinalToggleState(nextValue);
      } catch (error) {
        setInitialFinalToggleState(previousValue);
        throw error;
      }
    });
  });

  seek?.addEventListener("input", () => {
    render();
    seekActionRunner.begin();
    seekActionRunner();
  });

  seek?.addEventListener("change", () => {
    render();
    seekActionRunner.flushAndResume();
  });

  document
    .querySelectorAll(".view-selector .view-button[data-processor-key][data-action-key]")
    .forEach((button) => {
      button.addEventListener("click", () => {
        void runSafe("predefinedView.action", async () => {
          const processorKey = button.dataset.processorKey || "predefinedView";
          const actionKey = button.dataset.actionKey || "front";
          await runProcessorAction(bridge, processorKey, actionKey);
          setActiveViewButton(actionKey);
        });
      });
    });

  bridge.subscribeProcessor("animation", () => {
    void runSafe("animation.sync", () => syncAnimationState(bridge));
  });
  bridge.subscribeProcessor("initialFinal", () => {
    void runSafe("initialFinal.sync", () => syncInitialFinalState(bridge));
  });

  void runSafe("initialSync.animation", () => syncAnimationState(bridge));
  // wasm is not ready yet at bind as a rule; first update after initialization syncs state anyway
  syncInitialFinalState(bridge).catch((error) => {
    if (typeof error?.status === "number") {
      console.debug("[PatientViewer] initialSync.initialFinal skipped:", error.message);
    } else {
      console.error("[PatientViewer] initialSync.initialFinal failed:", error);
    }
  });
}

class WasmProcessorProxy {
  constructor(key, name, bridge) {
    this.key = key;
    this.name = name;
    this.bridge = bridge;
  }

  async getState() {
    return this.bridge.getState(this.name);
  }

  async action(payload = {}) {
    return this.bridge.action(this.name, payload);
  }

  onUpdate(callback) {
    return this.bridge.subscribeProcessor(this.name, callback);
  }
}

class WasmControllerBridge {
  constructor(moduleObj) {
    this.moduleObj = moduleObj;
    this.availableProcessors = uniqueStrings(Object.values(AVAILABLE_PROCESSORS));
    this.processorsByName = new Map();
    this.processorsByKey = {};
    this.listeners = new Set();
    this.processorListeners = new Map();
  }

  static async create(moduleObj, { timeoutMs = 30000 } = {}) {
    const bridge = new WasmControllerBridge(moduleObj);
    await bridge.init(timeoutMs);
    return bridge;
  }

  async init(timeoutMs) {
    await withTimeout(waitRuntimeReady(this.moduleObj), timeoutMs, "Runtime init");

    if (this.moduleObj.pthreadPoolReady) {
      await withTimeout(this.moduleObj.pthreadPoolReady, timeoutMs, "pthread pool ready");
    }

    if (typeof this.moduleObj.ccall !== "function") {
      throw new Error("Module.ccall is not available");
    }

    await this.refreshProcessors();
    this.moduleObj.onRemoteUpdate = (updated) => {
      const names = normalizeProcessorList(updated);
      setTimeout(() => this.handleUpdates(names), 0);
    };

    await withTimeout(
      Promise.resolve(
        this.moduleObj.ccall(
          "setRemoteUpdateListenerEnabled",
          "number",
          ["number"],
          [1]
        )
      ),
      timeoutMs,
      "ccall:setRemoteUpdateListenerEnabled"
    );
  }

  keyForName(name) {
    const entry = Object.entries(AVAILABLE_PROCESSORS).find(([, value]) => value === name);
    return entry ? entry[0] : name;
  }

  ensureProcessor(name) {
    const normalizedName = String(name);
    const key = this.keyForName(normalizedName);

    if (!this.processorsByName.has(normalizedName)) {
      const proxy = new WasmProcessorProxy(key, normalizedName, this);
      this.processorsByName.set(normalizedName, proxy);
      this.processorsByKey[key] = proxy;
    }

    return this.processorsByName.get(normalizedName);
  }

  getProcessor(nameOrKey) {
    const key = String(nameOrKey);
    if (this.processorsByKey[key]) {
      return this.processorsByKey[key];
    }
    return this.ensureProcessor(key);
  }

  getProcessorsObject() {
    return { ...this.processorsByKey };
  }

  async ccallString(fnName, argTypes = [], args = [], timeoutMs = 10000) {
    const raw = await withTimeout(
      Promise.resolve(this.moduleObj.ccall(fnName, "string", argTypes, args)),
      timeoutMs,
      `ccall:${fnName}`
    );
    return typeof raw === "string" ? raw : "";
  }

  async refreshProcessors() {
    const raw = await this.ccallString("getAvailableProcessors", [], []);
    const parsed = parseMaybeJson(raw);
    const dynamic = Array.isArray(parsed) ? parsed.map(String) : [];

    this.availableProcessors = uniqueStrings([...this.availableProcessors, ...dynamic]);
    this.availableProcessors.forEach((name) => this.ensureProcessor(name));
    return this.availableProcessors;
  }

  subscribe(callback) {
    this.listeners.add(callback);
    return () => this.listeners.delete(callback);
  }

  subscribeProcessor(nameOrKey, callback) {
    const processor = this.getProcessor(nameOrKey);
    const key = processor.name;

    if (!this.processorListeners.has(key)) {
      this.processorListeners.set(key, new Set());
    }

    const set = this.processorListeners.get(key);
    set.add(callback);
    return () => set.delete(callback);
  }

  handleUpdates(names) {
    const changed = uniqueStrings(names);
    changed.forEach((name) => this.ensureProcessor(name));

    if (!changed.length) {
      return;
    }

    this.listeners.forEach((callback) => {
      try {
        callback(changed, this);
      } catch (error) {
        console.error("[PatientViewer] Update listener failed:", error);
      }
    });

    changed.forEach((name) => {
      const set = this.processorListeners.get(name);
      if (!set) {
        return;
      }

      const processor = this.getProcessor(name);
      set.forEach((callback) => {
        try {
          callback(processor, name);
        } catch (error) {
          console.error("[PatientViewer] Processor listener failed:", error);
        }
      });
    });
  }

  async getState(nameOrKey) {
    const processor = this.getProcessor(nameOrKey);
    const raw = await this.ccallString("getProcessorState", ["string"], [processor.name]);
    return parseMaybeJson(raw);
  }

  async action(nameOrKey, payload = {}) {
    const processor = this.getProcessor(nameOrKey);
    const request = typeof payload === "string"
      ? payload
      : JSON.stringify({ ...payload, Processor: processor.name });

    const raw = await this.ccallString("executeCommand", ["string"], [request]);
    return parseMaybeJson(raw);
  }
}

if (typeof Module === "undefined") {
  console.error("[PatientViewer] Global Module is not defined");
} else {
  window.patientViewerWasmReady = WasmControllerBridge.create(Module, { timeoutMs: 30000 })
    .then((bridge) => {
      window.patientViewerWasm = bridge;
      window.patientViewerController = null;
      window.patientViewerProcessors = bridge.getProcessorsObject();
      window.patientViewerAvailableProcessors = AVAILABLE_PROCESSORS;
      window.patientViewerProcessorActions = PROCESSOR_ACTIONS;
      bindUiActions(bridge);
      window.addEventListener("beforeunload", () => {
        try {
          Module.ccall("setRemoteUpdateListenerEnabled", "number", ["number"], [0]);
        } catch (_) {}
      });
      console.log("[PatientViewer] ccall bridge initialized");
      return bridge;
    })
    .catch((error) => {
      console.error("[PatientViewer] ccall bridge initialization failed:", error);
      throw error;
    });
}
