(function () {
    const link = document.getElementById('app-favicon');
    if (!link) return;

    const ANIMATION_TICK = 125;
    const SI_APP_READY = 'smileinspector:app-ready';

    const originalIcon = { href: link.getAttribute('href'), type: link.getAttribute('type') };

    let lastDrawn = null;
    let loaderDegrees = 0;

    const loaderFrame = (degrees) =>
        '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 32 32">' +
        '<circle cx="16" cy="16" r="12" fill="none" stroke="#D5D9E2" stroke-width="4"/>' +
        '<path d="M16 4a12 12 0 0 1 12 12" fill="none" stroke="#8A94A6" stroke-width="4" stroke-linecap="round"' +
        ' transform="rotate(' + degrees + ' 16 16)"/>' +
        '</svg>';

    const setFaviconAttrs = (href, type) => {
        link.setAttribute('type', type);
        link.setAttribute('href', href);
        lastDrawn = href;
    };

    // WASM can change icon on its own
    const isIconChangedExternally = () => link.getAttribute('href') !== lastDrawn;

    const drawFavicon = () => {
        setFaviconAttrs('data:image/svg+xml,' + encodeURIComponent(loaderFrame(loaderDegrees)), 'image/svg+xml');
        loaderDegrees = (loaderDegrees + 45) % 360;
    };

    drawFavicon();
    const timer = setInterval(() => {
        if (isIconChangedExternally()) clearInterval(timer);
        else drawFavicon();
    }, ANIMATION_TICK);

    window.addEventListener(
        SI_APP_READY,
        () => {
            clearInterval(timer);
            if (!isIconChangedExternally()) setFaviconAttrs(originalIcon.href, originalIcon.type);
        },
        { once: true },
    );
})();
