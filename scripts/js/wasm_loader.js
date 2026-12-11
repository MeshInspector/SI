(function () {
    const body = document.body;
    const overlay = document.getElementById('wasm-loader');
    const readyEventName = 'smileinspector:app-ready';
    let isReady = false;
    let hasError = false;

    const markReady = source => {
        if (isReady || hasError) {
            return;
        }

        isReady = true;
        body.classList.add('wasm-ready');

        if (overlay) {
            overlay.setAttribute('aria-hidden', 'true');
        }

        console.log('[WasmLoader] Ready:', source);
    };

    const markError = message => {
        if (hasError) {
            return;
        }

        hasError = true;
        body.classList.add('wasm-ready');

        if (overlay) {
            overlay.classList.add('has-error');
            overlay.setAttribute('aria-hidden', 'false');
        }

        console.error('[WasmLoader] Startup failed:', message);
    };

    window.addEventListener(readyEventName, event => {
        console.log('[WasmLoader] Explicit ready event received:', event.type);
        markReady(event.type);
    }, { once: true });

    window.SmileInspectorWasmLoader = {
        markError,
        markReady,
        readyEventName,
    };
})();
